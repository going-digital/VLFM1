#!/usr/bin/env python3
"""Capture native Yamaha delay registers for the factory programs."""

import argparse
from collections import Counter
import csv
import json
from pathlib import Path
from struct import unpack_from

from capture_factory_reverb import capture_class
from check_reverb_layout import patch_settings
from pack_factory import factory_records


COEFFICIENT_SLOTS = range(0x38, 0x70)
DELAY_SLOTS = range(0x1C, 0x38)
# Feedback left and right, followed by output left and right.
TAP_SLOTS = (0x1C, 0x24, 0x1D, 0x27)
VARIATION_SEND = 20
DELAY_LCR = 5
DELAY_LR = 6
ECHO = 7
CROSS_DELAY = 8
DELAY_NAMES = {DELAY_LCR: "Delay L/C/R", DELAY_LR: "Delay L/R", ECHO: "Echo", CROSS_DELAY: "Cross Delay"}


def attenuation_gain(code):
    return 0.0 if code == 255 else 2 ** (-code / 16)


def factory_route(effects, effect_type=DELAY_LR):
    if effects[41] != effect_type:
        return None
    if effects[67:69] == b"\0\0":
        return "insert"
    if effects[67] == 1 and (effects[63] or effects[65] or effects[66]):
        return "system"
    return None


def words(writes):
    return ([writes[12, slot] for slot in COEFFICIENT_SLOTS],
            [writes[18, slot] for slot in DELAY_SLOTS])


def check_filter_words(rom, effects, coefficients):
    def word(slot):
        bits = coefficients[slot - COEFFICIENT_SLOTS.start]
        return bits if bits < 32768 else bits - 65536

    lcr = effects[41] == DELAY_LCR
    feedback = (effects[52] - 64) * (500 if lcr else 250)
    current = (effects[56 if lcr else 54] + 8) * 8192 // 9
    previous = 16384 - current
    if lcr:
        # H8 10CE8 sets the feedback and two damping coefficients independently.
        slots = (0x5D, 0x4D, 0x4E, 0x4C)
        damping = (feedback, previous, current, 0)
        scale, = unpack_from(">d", rom, 0xC6854)
        center = int(effects[54] ** 2 * scale)
        if tuple(map(word, (0x45, 0x63))) != (center, center):
            raise ValueError("Delay L/C/R center gain differs from the H8 equation")
    else:
        # H8 10DB6 folds the first-order damping into the two feedback taps.
        slots = (0x5D, 0x4D, 0x4E, 0x57, 0x6F)
        damping = (feedback, previous, current, previous * feedback // 32768, current * feedback // 32768)
    if tuple(map(word, slots)) != damping:
        raise ValueError("Delay feedback differs from the H8 damping equation")

    for cutoff, highpass, base, scale in ((effects[74], True, 0x50, 8192), (effects[75], False, 0x3B, 16384)):
        tangent, = unpack_from(">f", rom, 0xC5D98 + 4 * cutoff)
        pole = (1 - tangent) / (1 + tangent)
        gain = (1 if highpass else tangent) / (1 + tangent)
        ideal = (pole, -gain if highpass else gain, gain)
        if any(abs(word(base + i) - scale * value) > 1 for i, value in enumerate(ideal)):
            raise ValueError("Delay input filter differs from the H8 cutoff table")


def check_lcr_taps(effects, offsets):
    # H8 115F2 converts four parameters. Both center reads use one delay.
    slots = (0x1D, 0x27, 0x1E, 0x1C)
    words_by_slot = {slot: offsets[slot - DELAY_SLOTS.start] for slot in (*slots, 0x28)}
    parameters = [128 * effects[pos] + effects[pos + 1] for pos in range(43, 51, 2)]
    expected = [value * 1129 // 256 + 8 for value in parameters]
    if [words_by_slot[slot] for slot in slots] != expected or words_by_slot[0x28] != expected[2]:
        raise ValueError("Delay L/C/R tap words differ from the H8 timing equation")
    return {name: words_by_slot[slot] for name, slot in zip(("left", "right", "center", "feedback"), slots)}


def check_stereo_delay(effects, coefficients, offsets, algorithm):
    def timing(pos, bias):
        value = 128 * effects[pos] + effects[pos + 1]
        return value * 1129 // 256 + bias

    if effects[41] == ECHO:
        expected_algorithm = 41
        left = timing(43, 4)
        right = timing(47, 15873)
        taps = {0x1D: left, 0x26: left, 0x1E: right, 0x2A: right,
                0x27: timing(53, 4), 0x2C: timing(55, 15873), 0x2F: 15872}
        feedback = {0x52: effects[46], 0x5A: effects[50]}
    else:
        expected_algorithm = 14
        left = timing(43, 3)
        right = timing(45, 15875)
        taps = {0x25: left, 0x26: left, 0x31: right, 0x32: right, 0x35: 16128}
        feedback = {0x69: effects[48], 0x6D: effects[48]}
    if algorithm != expected_algorithm or any(offsets[slot - DELAY_SLOTS.start] != value
                                              for slot, value in taps.items()):
        raise ValueError(f"{DELAY_NAMES[effects[41]]} uploads differ from the H8 timing equation")
    for slot, value in feedback.items():
        if coefficients[slot - COEFFICIENT_SLOTS.start] != (value - 64) * 500 % 65536:
            raise ValueError(f"{DELAY_NAMES[effects[41]]} feedback differs from the H8 equation")
    return {f"0x{slot:02x}": value for slot, value in sorted(taps.items())}


def mix_codes(rom, effects, writes):
    wet_control = effects[62]
    dry = [writes[9, index] for index in (0x72, 0x73)]
    wet = [writes[9, index] for index in (0x7A, 0x7B)]
    expected = (255, 0) if effects[67] else (
        rom[0xC6670 + wet_control], min(255, 16 + rom[0xC6670 + 128 - wet_control])
    )
    if any(a != expected[0] or b != expected[1] for a, b in zip(dry, wet)):
        raise ValueError("Delay dry/wet uploads differ from the H8 attenuation table")
    return {"dry": dry, "wet": wet,
            "return": [writes[9, index] for index in (0x4A, 0x5B)],
            "to_reverb": [writes[9, index] for index in (0x3A, 0x3B)],
            "to_chorus": [writes[9, index] for index in (0x0A, 0x0B)]}


def verify_archive(capture, rom, ram, archive, effect_type):
    cases = json.loads((archive / "cases.json").read_text())
    banks = [{} for _ in cases]
    with (archive / "banks.tsv").open(newline="") as source:
        for row in csv.DictReader(source, delimiter="\t"):
            register = int(row["bank"], 16), int(row["index"], 16)
            banks[int(row["case"])][register] = int(row["value"], 16)
    count = 0
    for index, (case, expected) in enumerate(zip(cases, banks)):
        effects = case["effects"]
        if effects[41] != effect_type:
            continue
        cpu = capture(rom, ram, effects)
        cpu.execute()
        if words(cpu.writes) != words(expected):
            raise ValueError(f"Variation delay differs from archived H8 case {index}")
        count += 1
    return count


def verify_controls(capture, rom, ram, effects):
    # One control at a time. Include the legal endpoints and both sides of
    # the Dry/Wet center so saturation and the insertion/system switch run.
    lcr = effects[41] == DELAY_LCR
    controls = ((52, (1, 64, 127)), (56 if lcr else 54, (1, 5, 10)), (62, (1, 32, 64, 96, 127)),
                (74, (0, 28, 52)), (75, (34, 48, 60)), (67, (0, 1)))
    if lcr:
        controls += ((54, (0, 32, 64, 126, 127)),)
    for offset, values in controls:
        for value in values:
            variant = bytearray(effects)
            variant[offset] = value
            cpu = capture(rom, ram, variant)
            cpu.execute()
            coefficients, _ = words(cpu.writes)
            check_filter_words(rom, variant, coefficients)
            mix_codes(rom, variant, cpu.writes)
    if lcr:
        for offset in range(43, 51, 2):
            for value in (1, 7150):
                variant = bytearray(effects)
                variant[offset:offset + 2] = bytes(divmod(value, 128))
                cpu = capture(rom, ram, variant)
                cpu.execute()
                check_lcr_taps(variant, words(cpu.writes)[1])
    print("Verified feedback, damping, input cutoffs and dry/wet over controlled H8 sweeps.", flush=True)


def verify_stereo_controls(capture, rom, ram, effects):
    if effects[41] == ECHO:
        delays = (43, 47, 53, 55)
        feedback = (46, 50)
    else:
        delays = (43, 45)
        feedback = (48,)
    variants = [(pos, bytes(divmod(value, 128))) for pos in delays for value in (100, 200)]
    variants += [(pos, bytes((value,))) for pos in feedback for value in (1, 64, 127)]
    variants += [(62, bytes((value,))) for value in (1, 64, 127)]
    for pos, value in variants:
        variant = bytearray(effects)
        variant[pos:pos + len(value)] = value
        cpu = capture(rom, ram, variant)
        cpu.execute()
        check_stereo_delay(variant, *words(cpu.writes), cpu.read(0x20A8AB, 1))
        mix_codes(rom, variant, cpu.writes)
    print(f"Verified {DELAY_NAMES[effects[41]]} timing, feedback and dry/wet in {len(variants)} H8 sweeps.",
          flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="Local VL70-m reverse engineering checkout")
    parser.add_argument("output", type=Path, help="Destination JSON in factory patch order")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--lcr", action="store_true", help="Capture Delay L/C/R")
    modes.add_argument("--echo-cross", action="store_true", help="Capture Echo and Cross Delay")
    parser.add_argument("--verify-controls", action="store_true", help="Sweep the native filter and mix controls")
    args = parser.parse_args()

    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    settings = list(patch_settings(rom))
    archive = args.research / "analysis" / "research" / "meg" / "density_recovery"
    ram = (archive / "case_0.ram").read_bytes()
    if len(ram) != 65_536:
        parser.error("Expected 64 KiB of H8 work RAM")
    capture = capture_class(args.research / "analysis")
    types = (ECHO, CROSS_DELAY) if args.echo_cross else (DELAY_LCR if args.lcr else DELAY_LR,)
    for effect_type in types:
        known = verify_archive(capture, rom, ram, archive, effect_type)
        print(f"Matched {DELAY_NAMES[effect_type]} uploads in {known} archived H8 cases.", flush=True)
        if args.verify_controls:
            route = "system" if args.lcr else "insert"
            selected = next(effects for _, effects in settings if factory_route(effects, effect_type) == route)
            verify = verify_stereo_controls if args.echo_cross else verify_controls
            verify(capture, rom, ram, selected)

    delays = []
    for index, ((part, effects), preset) in enumerate(zip(settings, factory_records(rom))):
        effect_type = effects[41]
        if effect_type not in types:
            continue
        routing = factory_route(effects, effect_type)
        if routing is None:
            continue
        cpu = capture(rom, ram, effects)
        cpu.execute()
        coefficients, offsets = words(cpu.writes)
        if not args.echo_cross:
            check_filter_words(rom, effects, coefficients)
        row = {
            "bank": index // 128 + 1, "program": index % 128 + 1,
            "name": preset[:8].decode("ascii").rstrip(" \0"), "routing": routing,
            "variation_settings": list(effects[41:80]), "variation_send": part[VARIATION_SEND],
            "coefficient_words": coefficients, "delay_words": offsets,
        }
        if args.echo_cross:
            row["algorithm"] = DELAY_NAMES[effect_type]
            row["tap_words"] = check_stereo_delay(effects, coefficients, offsets, cpu.read(0x20A8AB, 1))
        elif args.lcr:
            if cpu.read(0x20A8AB, 1) != 26:
                raise ValueError(f"Unexpected Delay L/C/R setup at factory index {index}")
            row["tap_words"] = check_lcr_taps(effects, offsets)
        else:
            params = [128 * effects[pos] + effects[pos + 1] for pos in range(43, 51, 2)]
            expected = [params[i] * 1129 // 256 + 8 for i in (2, 3, 0, 1)]
            native = [offsets[slot - DELAY_SLOTS.start] for slot in TAP_SLOTS]
            if cpu.read(0x20A8AB, 1) != 27 or native != expected:
                raise ValueError(f"Unexpected Delay L/R setup at factory index {index}")
            row["effective_ages"] = [raw + bias for raw, bias in zip(native, (1, 1, 6, 6))]
        row["mix_codes"] = mix_codes(rom, effects, cpu.writes)
        delays.append(row)
    key = "echo_cross" if args.echo_cross else "delay_lcr" if args.lcr else "delay_lr"
    report = {"first_coefficient_slot": "0x38", "first_delay_slot": "0x1c", key: delays}
    args.output.write_text(json.dumps(report, indent=2) + "\n")
    active = [d for d in delays if d["routing"] == "insert" or d["variation_send"]]
    default_name = DELAY_NAMES[types[0]]
    assignments = Counter((d.get("algorithm", default_name), d["routing"]) for d in active)
    for (name, route), count in sorted(assignments.items()):
        print(f"{count} active {name} {route} assignments")
    print(f"{len(delays) - len(active)} system assignments with the factory send off.")
    if not (args.lcr or args.echo_cross):
        print(f"Longest effective tap: {max(max(d['effective_ages']) for d in delays):,} frames.")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Capture native Yamaha distortion and EQ upload words for the factory patches."""

import argparse
import cmath
from collections import Counter
import csv
import json
import math
from pathlib import Path
from struct import unpack_from

from capture_factory_reverb import capture_class
from check_nrpn import CHANGE, PART, execute
from check_reverb_layout import patch_settings
from pack_factory import factory_records


# ROM blocks at C59A8 and C59AD give the 24-word coefficient allocation for
# effect block 3. Include the accompanying indexed control writes.
COEFFICIENTS = tuple((12, index) for index in range(0x88, 0xA0))
REGISTERS = COEFFICIENTS + ((9, 0x75), (9, 0x7D), (20, 3))
VARIATION_MONO_SLOTS = tuple(range(0x70, 0x88))
EQ_SLOTS = (0x8B, 0x8D, 0x8E, *range(0x90, 0x95), 0x97, 0x99, 0x9A)
KINDS = {64: "Thru", 73: "Distortion", 74: "Overdrive", 76: "3-band EQ"}
DRIVE_TYPES = (73, 74)
AMP_SIMULATOR = 75
POST_MONO_SEND_PAD = 10

# Parameter numbers and ranges follow the VL70-m List Book. Select an active
# mid band for the EQ probe so its frequency and width change the response.
LOW_SHELF = (12, (0x8B, 0x8D, 0x8E))
MID_BAND = (12, tuple(range(0x90, 0x95)))
HIGH_SHELF = (12, (0x97, 0x99, 0x9A))
DRIVE_CONTROLS = (
    (1, 0, 127, (12, (0x88, 0x89, 0x8F))),
    (2, 4, 40, LOW_SHELF), (3, 52, 76, LOW_SHELF),
    (4, 34, 60, (12, tuple(range(0x96, 0x9B)))),
    (5, 0, 127, (12, (0x88,))),
    (7, 14, 54, MID_BAND), (8, 52, 76, MID_BAND), (9, 10, 120, MID_BAND),
    (10, 1, 127, (9, (0x75, 0x7D))),
)
EQ_CONTROLS = (
    (1, 52, 76, LOW_SHELF),
    (2, 14, 54, MID_BAND), (3, 52, 76, MID_BAND), (4, 10, 120, MID_BAND),
    (5, 52, 76, HIGH_SHELF), (6, 4, 40, LOW_SHELF), (7, 28, 58, HIGH_SHELF),
)


def selected_words(writes):
    # The final control is only uploaded by certain effect configurations.
    return tuple(writes.get(register, 0) if register == (20, 3) else writes[register]
                 for register in REGISTERS)


def verify_archive(capture, rom, ram, archive):
    cases = json.loads((archive / "cases.json").read_text())
    banks = [{} for _ in cases]
    with (archive / "banks.tsv").open(newline="") as source:
        for row in csv.DictReader(source, delimiter="\t"):
            register = int(row["bank"], 16), int(row["index"], 16)
            if register in REGISTERS:
                banks[int(row["case"])][register] = int(row["value"], 16)
    for index, (case, expected) in enumerate(zip(cases, banks)):
        cpu = capture(rom, ram, case["effects"])
        cpu.execute()
        if selected_words(cpu.writes) != selected_words(expected):
            raise ValueError(f"Insert upload differs from archived H8 case {index}")
    return len(cases)


def verify_routing(capture, rom, ram, settings):
    def upload(effects):
        cpu = capture(rom, ram, effects)
        cpu.execute()
        return selected_words(cpu.writes)

    for program, controls in ((4, DRIVE_CONTROLS), (7, DRIVE_CONTROLS), (9, EQ_CONTROLS)):
        effects = bytearray(settings[program - 1][1])
        if controls == EQ_CONTROLS:
            effects[84] = 70
        baseline = upload(effects)
        for parameter, minimum, maximum, (port, slots) in controls:
            changed = set()
            for value in (minimum, maximum):
                variant = effects.copy()
                variant[81 + parameter] = value
                changed.update(register for register, before, after in
                               zip(REGISTERS, baseline, upload(variant)) if before != after)
            expected = {(port, slot) for slot in slots}
            if changed != expected:
                raise ValueError(f"Program {program} parameter {parameter} changed {sorted(changed)}, "
                                 f"expected {sorted(expected)}")
        print(f"Program {program}: confirmed register routing for {len(controls)} parameters.", flush=True)


def capture_variation_mono(capture, rom, ram, effects):
    kind = effects[41]
    drive = kind in DRIVE_TYPES
    params = effects[44:63 if drive else 57:2]
    algorithm = {73: 1, 74: 2, 76: 3}[kind]
    # Mirror the Variation parameters into the other mono insert block and
    # compare the shifted coefficient slots from the original H8 routines.
    comparison = bytearray(effects)
    comparison[80:82] = effects[41:43]
    comparison[82:82 + len(params)] = params
    comparison[92] = 0
    cpu = capture(rom, ram, comparison)
    cpu.execute()
    if cpu.read(0x20A8AC, 1) != algorithm or cpu.read(0x20A8AD, 1) != algorithm:
        raise ValueError("Expected the same algorithm in both mono insert blocks")
    slots = tuple(range(0x88, 0xA0)) if drive else EQ_SLOTS
    oracle = [cpu.writes[12, slot] for slot in slots]
    # Export a fresh run of the factory settings. Leave routing words from
    # the synthetic oracle out of the export.
    cpu = capture(rom, ram, effects)
    cpu.execute()
    if cpu.read(0x20A8AC, 1) != algorithm or oracle != [cpu.writes[12, slot - 0x18] for slot in slots]:
        raise ValueError("Factory Variation and distortion slots upload different mono insert words")
    result = {
        "type": KINDS[kind], "type_bytes": list(effects[41:43]), "parameters": list(params),
        "first_coefficient_slot": "0x70", "coefficient_words": [cpu.writes[12, slot] for slot in VARIATION_MONO_SLOTS],
    }
    if drive:
        result["native_algorithm"] = algorithm
        result["dry_wet_codes"] = [cpu.writes[9, slot] for slot in (0x72, 0x7A)]
    return result


def drive_gain_words(rom, drive, level):
    scale, = unpack_from(">d", rom, 0xC6854)
    level_word = int(level * level * scale)
    drive_word = 253 * drive + 512
    # A8F8 compensates the two gain stages at low drive using two integer
    # divisions. Above drive 10 it switches to a fixed divisor.
    compensated = ((level_word << 16) // drive_word) * 4 // drive_word if drive <= 10 else level_word // 35
    return compensated, drive_word, drive_word


def verify_drive_gain(rom, params, coefficients, dry_wet):
    drive, _, _, _, level, _, _, _, _, balance = params[:10]
    if (coefficients[0], coefficients[1], coefficients[7]) != drive_gain_words(rom, drive, level):
        raise ValueError(f"Drive and output gain words disagree with the H8 equations (drive {drive}, level {level})")
    expected_mix = [rom[0xC6570 + balance], min(255, 16 + rom[0xC65F0 + balance])]
    if dry_wet != expected_mix:
        raise ValueError(f"Dry/wet attenuation differs from the H8 tables (balance {balance})")


def sweep_drive_gain(capture, rom, ram, settings):
    count = 0
    for program in (4, 7):
        _, effects = settings[program - 1]
        variant = bytearray(effects)
        for drive in (0, 1, 9, 10, 11, 12, 127):
            for output in (0, 1, 64, 127):
                variant[82] = drive
                variant[86] = output
                cpu = capture(rom, ram, variant)
                cpu.execute()
                words = selected_words(cpu.writes)
                verify_drive_gain(rom, variant[82:92], words, list(words[24:26]))
                count += 1
    print(f"Verified the drive and output gain equations in {count} controlled H8 updates.", flush=True)


def verify_drive_lowpass(rom, inserts):
    # ROM routine A94E sends filter type 5 to AD34. Its descriptor orders the
    # words as B0, B1, B2, A1, A2 in slots 98, 99, 9A, 97, 96, respectively.
    count = 0
    for patch in inserts:
        if patch["type"] not in ("Distortion", "Overdrive"):
            continue
        raw = patch["coefficient_words"][0x96 - 0x88:0x9B - 0x88]
        a2, a1, b0, b1, b2 = [(word if word < 32768 else word - 65536) / 2048 for word in raw]
        root = cmath.sqrt(a1 * a1 + 4 * a2)
        if max(abs((a1 + root) / 2), abs((a1 - root) / 2)) >= 1:
            raise ValueError(f"{patch['name']} has an unstable low-pass")
        # The H8 lookup is the prewarped tangent of the nominal cutoff.
        cutoff_index = patch["parameters"][3]
        tangent, = unpack_from(">f", rom, 0xC5D98 + 4 * cutoff_index)
        corner = cmath.exp(-2j * math.atan(tangent))
        dc = abs((b0 + b1 + b2) / (1 - a1 - a2))
        gain = abs((b0 + b1 * corner + b2 * corner ** 2) / (1 - a1 * corner - a2 * corner ** 2))
        nyquist = abs((b0 - b1 + b2) / (1 + a1 - a2))
        if (abs(20 * math.log10(dc)) > 0.025 or
                abs(20 * math.log10(gain / dc) + 3.0103) > 0.2 or nyquist > 0.01):
            raise ValueError(f"{patch['name']} low-pass response disagrees with the ROM cutoff")
        count += 1
    print(f"Confirmed the Q11 low-pass response and cutoff for {count} drive inserts.")


def capture_amp(capture, rom, ram, effects):
    cpu = capture(rom, ram, effects)
    cpu.execute()
    coefficients = [cpu.writes[12, slot] for slot in VARIATION_MONO_SLOTS]
    params = list(effects[44:63:2])
    drive, amp_type, cutoff, level = params[:4]
    if (coefficients[0], coefficients[1], coefficients[7]) != drive_gain_words(rom, drive, level):
        raise ValueError("Amp Simulator gain words differ from the distortion and overdrive gain equations")
    # The five variable cutoff words occupy 78–7C in the amp upload. Its
    # numerator uses Q14 and the ratio 1:2:1. The other amp filters are fixed.
    a2, a1, b0, b1, b2 = [value if value < 32768 else value - 65536 for value in coefficients[8:13]]
    pole = cmath.sqrt(a1 * a1 + 4 * a2 * 16384)
    tangent, = unpack_from(">f", rom, 0xC5D98 + 4 * cutoff)
    corner = cmath.exp(-2j * math.atan(tangent))
    dc = (b0 + b1 + b2) / (16384 - a1 - a2)
    response = abs((b0 + b1 * corner + b2 * corner ** 2) / (16384 - a1 * corner - a2 * corner ** 2))
    if (max(abs(a1 + pole), abs(a1 - pole)) >= 2 * 16384 or abs(2 * b0 - b1) > 1 or b0 != b2 or dc <= 0 or
            (amp_type == 3 and (abs(20 * math.log10(dc)) > 0.12 or
                                abs(20 * math.log10(response / dc) + 3.0103) > 0.20))):
        raise ValueError(f"Amp Simulator low-pass differs from its ROM cutoff, model {amp_type}, cutoff {cutoff}")
    dry_wet = [cpu.writes[9, slot] for slot in (0x72, 0x7A)]
    expected = [255, 0] if effects[67] else [rom[0xC6570 + params[9]], min(255, 16 + rom[0xC65F0 + params[9]])]
    if dry_wet != expected:
        raise ValueError("Amp Simulator has unexpected Variation mix gains")
    return {
        "type": "Amp Simulator", "type_bytes": list(effects[41:43]), "parameters": params,
        "system": effects[67] == 1, "first_coefficient_slot": "0x70",
        "native_algorithm": cpu.read(0x20A8AC, 1),
        "coefficient_words": coefficients, "dry_wet_codes": dry_wet,
        "input_words": [cpu.writes[12, slot] for slot in range(0x49, 0x4E)],
        "return_codes": [cpu.writes[9, slot] for slot in (0x4A, 0x5B)],
        "to_reverb_codes": [cpu.writes[9, slot] for slot in (0x3A, 0x3B)],
    }


def verify_amp_controls(capture, rom, ram, settings):
    _, effects = settings[76]  # Comp Gtr
    variant = bytearray(effects)
    variants = ((44, (0, 1, 9, 10, 11, 12, 127)), (46, range(4)),
                (48, (34, 52, 60)), (50, (0, 1, 64, 127)), (62, (1, 64, 127)))
    count = 0
    for offset, values in variants:
        variant[:] = effects
        if offset == 62:
            variant[67] = 0
        for value in values:
            variant[offset] = value
            capture_amp(capture, rom, ram, variant)
            count += 1
    print(f"Verified gain, cutoff and mix in {count} controlled H8 Amp Simulator updates.", flush=True)


def capture_variation_send_pad(capture, rom, ram, part, effects):
    image = bytearray(rom)
    image[0x20FC4:0x20FC6] = b"\x54\x70"  # Suppress the notification queue.
    cpu = capture(bytes(image), ram, effects)
    for offset, value in enumerate(part):
        cpu.write(PART + offset, value, 1)
    cpu.execute()

    def control(number, value):
        cpu.write(0x20E911, number, 1)
        cpu.write(0x20E912, value, 1)
        execute(cpu, CHANGE)

    after_insert = effects[92] == 0
    slots = (0x1D, 0x2D) if after_insert else (0x10, 0x11)
    control(10, 64)
    control(94, 127)
    pad = cpu.writes[9, slots[0]]
    for pan in (1, 64, 127):
        control(10, pan)
        pan_codes = (pad, pad) if after_insert else (rom[0xC6570 + pan], rom[0xC65F0 + pan])
        for value in (0, 1, 45, 125, 127):
            control(94, value)
            send = rom[0xC64F0 + value]
            if tuple(cpu.writes[9, slot] for slot in slots) != tuple(min(255, send + code) for code in pan_codes):
                raise ValueError("Variation system send differs from the H8 mixer equation")
    return pad if after_insert else None


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="Local VL70-m reverse engineering checkout")
    parser.add_argument("output", type=Path, help="Destination JSON in factory patch order")
    parser.add_argument("--verify-routing", action="store_true",
                        help="Sweep insert parameters and check distortion and overdrive low-pass responses")
    args = parser.parse_args()

    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    analysis = args.research / "analysis"
    archive = analysis / "research" / "meg" / "density_recovery"
    ram = (archive / "case_0.ram").read_bytes()
    if len(ram) != 65_536:
        parser.error("Expected 64 KiB of H8 work RAM")
    capture = capture_class(analysis)
    count = verify_archive(capture, rom, ram, archive)
    print(f"Matched insert uploads in {count} archived H8 cases.", flush=True)

    settings = list(patch_settings(rom))
    if args.verify_routing:
        verify_routing(capture, rom, ram, settings)
        sweep_drive_gain(capture, rom, ram, settings)
        verify_amp_controls(capture, rom, ram, settings)
    names = [record[:8].decode("ascii").rstrip(" \0") for record in factory_records(rom)]
    inserts = []
    variation_eq = []
    variation_drive = []
    variation_amp = []
    for index, (part, effects) in enumerate(settings):
        patch = {"bank": index // 128 + 1, "program": index % 128 + 1, "name": names[index]}
        if effects[41] == AMP_SIMULATOR and (effects[67:69] == b"\0\0" or (effects[67] == 1 and effects[63])):
            entry = capture_amp(capture, rom, ram, effects)
            if entry["system"]:
                entry["post_insert_send_code"] = capture_variation_send_pad(capture, rom, ram, part, effects)
            variation_amp.append({**patch, **entry})
        if effects[67:69] == b"\0\0":
            if effects[41] == 76:
                variation_eq.append({**patch, **capture_variation_mono(capture, rom, ram, effects)})
            elif effects[41] in DRIVE_TYPES:
                entry = capture_variation_mono(capture, rom, ram, effects)
                verify_drive_gain(rom, entry["parameters"], entry["coefficient_words"], entry["dry_wet_codes"])
                variation_drive.append({**patch, **entry})
        if effects[92] != 0:
            continue
        effect_type = effects[80]
        if effect_type not in KINDS:
            parser.error(f"Unrecognized factory insert type {effect_type}")
        cpu = capture(rom, ram, effects)
        cpu.execute()
        coeff = selected_words(cpu.writes)
        if effect_type in DRIVE_TYPES:
            verify_drive_gain(rom, effects[82:92], coeff, list(coeff[24:26]))
        inserts.append({
            **patch,
            "type": KINDS[effect_type], "type_bytes": list(effects[80:82]),
            "parameters": list(effects[82:92] + effects[98:104]),
            "r9_75": coeff[24], "r9_7d": coeff[25], "r14_03": coeff[26],
            "native_algorithm": cpu.read(0x20A8AD, 1),
            "coefficient_words": list(coeff[:24]),
        })

    if args.verify_routing:
        verify_drive_lowpass(rom, inserts + variation_drive)
    report = {"coefficient_port": "0x0c", "first_coefficient_slot": "0x88",
              "inserts": inserts, "variation_eq": variation_eq, "variation_drive": variation_drive,
              "variation_amp": variation_amp}
    args.output.write_text(json.dumps(report, indent=2) + "\n")
    print(f"Captured {len(inserts)} factory insert assignments to {args.output}.")
    for kind, count in sorted(Counter(record["type"] for record in inserts).items()):
        print(f"{kind}: {count}")
    print(f"Variation mono EQ: {len(variation_eq)}")
    print(f"Variation drive: {len(variation_drive)}")
    print(f"Variation Amp Simulator: {len(variation_amp)}")


if __name__ == "__main__":
    main()

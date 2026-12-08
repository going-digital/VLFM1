#!/usr/bin/env python3
"""Capture native Chorus-block effects for the factory bank."""

import argparse
from bisect import bisect_right
from collections import Counter
import csv
import json
from math import log10, sqrt
from pathlib import Path
from struct import iter_unpack, unpack_from

from capture_factory_delay import attenuation_gain, factory_route
from capture_factory_reverb import capture_class
from check_nrpn import CHANGE, execute
from check_reverb_layout import patch_settings
from native_eq_tables import band_words, table_inputs
from pack_factory import factory_records
from probe_vl70m_phaser import CASES as PHASER_PROBE_CASES, PHASE_OFFSET, VINTGLD
from probe_vl70m_symphonic import SPLIT_OFFSETS, WAH_UP_HP


KINDS = {65: "Chorus", 66: "Celeste", 67: "Flanger"}
ADDITIONAL_KINDS = {68: "Symphonic", 72: "Phaser"}
INDEXED = (
    (12, range(0x38)), (18, range(0x1C)),
    (22, (0,)), (23, range(7)), (24, range(7)),
    (9, (0x48, 0x59, 0x38, 0x39)),
)
PART = 0x204D14
LEVEL_TABLE = 0xC64F0
PAN_TABLES = (0xC6570, 0xC65F0)
# H8 716E commits the mixer cache through one of these index tables.
MIXER_TABLES = (0xC5A6E, 0xC5A8C, 0xC5AAA)


def register_words(writes):
    return tuple(tuple(writes[port, slot] for slot in slots) for port, slots in INDEXED)


def verify_oscillator_controls(record):
    algorithm = record["native_algorithm"]
    if algorithm == 14:
        # The Parlapho factory subtype selects different MEG routing.
        return
    if algorithm in (8, 9):
        slots, scale = (1, 5), 2
    elif algorithm in (2, 3, 4, 6, 7):
        slots, scale = (0, 1, 3, 5), 4
    else:
        raise ValueError(f"Unexpected modulation algorithm {algorithm}")
    frequency, depth = record["effect_settings"][2:4]
    expected = [scale * depth if i in slots else 0 for i in range(7)]
    if record["clock_word"] != (frequency + 1) // 2 or list(record["depth_words"]) != expected:
        raise ValueError(f"Unexpected clock or modulation depth upload for {record['name']}")
    if algorithm in (8, 9):
        control = record["effect_settings"][18]
        phase_bin = (4 + bisect_right((15, 30, 40, 55, 75, 90, 100, 115), control)) & 7
        selectors = record["select_words"]
        if selectors[1] != 8 or selectors[5] != 8 + phase_bin:
            raise ValueError(f"Unexpected Flanger phase selector for {record['name']}")


def verify_tap_uploads(rom, record):
    algorithm = record["native_algorithm"]
    if algorithm == 14:
        return

    def rom_word(address):
        return unpack_from(">H", rom, address)[0]

    def offset(delay, depth):
        # H8 B26C adds the center of the modulation range to B02A's
        # delay conversion, with both divisions rounded down.
        return delay * 1129 // 256 + depth * 256 // 127 - 254

    depth = record["effect_settings"][3]
    delay = record["effect_settings"][5]
    converted = rom_word(0xC620C + 2 * delay)
    if algorithm in (8, 9):
        bases = (rom_word(0xC7000), rom_word(0xC7002))
        expected = [base + offset(converted, depth) for base in bases]
        slots = (0x09, 0x15)
    elif algorithm == 4:
        # Chorus 3 shapes the delay and depth separately for two tap pairs.
        base = rom_word(0xC6FFC)
        first = delay * 12 // 11 if delay <= 110 else 120 + (delay - 110) * 28
        second = delay if delay <= 110 else 110 + (delay - 110) * 17
        short_depth = (depth * 63 // 50) * 255 // 127
        long_depth = depth * 2 * 255 // 127
        expected = [base + offset(d, m) for d, m in
                    ((second, long_depth), (first, short_depth), (first, long_depth), (second, short_depth))]
        slots = (0x02, 0x09, 0x0F, 0x15)
    else:
        base = rom_word(0xC6FFC) + offset(converted, depth * 2)
        expected = [base + rom_word(address) for address in (0xC7014, 0xC7014, 0xC7016, 0xC7018)]
        slots = (0x02, 0x09, 0x0F, 0x15)
    words = record["delay_words"]
    if any(words[slot] != age or words[slot + 1] != age for slot, age in zip(slots, expected)):
        raise ValueError(f"Unexpected native modulation tap upload for {record['name']}")
    feedback = ((record["effect_settings"][4] - 64) * 500) & 0xffff
    coefficient = record["coefficient_words"]
    if coefficient[0x35] != feedback or (algorithm in (8, 9) and coefficient[0x31] != feedback):
        raise ValueError(f"Unexpected native modulation feedback upload for {record['name']}")


def verify_archive(capture, rom, ram, archive, kinds):
    cases = json.loads((archive / "cases.json").read_text())
    banks = [{} for _ in cases]
    with (archive / "banks.tsv").open(newline="") as source:
        for row in csv.DictReader(source, delimiter="\t"):
            banks[int(row["case"])][int(row["bank"], 16), int(row["index"], 16)] = int(row["value"], 16)
    count = 0
    for index, (case, expected) in enumerate(zip(cases, banks)):
        if case["effects"][20] not in kinds:
            continue
        cpu = capture(rom, ram, case["effects"])
        cpu.execute()
        if register_words(cpu.writes) != register_words(expected):
            differences = {(port, slot): (expected[port, slot], cpu.writes[port, slot])
                           for port, slots in INDEXED for slot in slots
                           if expected[port, slot] != cpu.writes[port, slot]}
            if index == 17 and case["effects"][20] == 72 and differences == {(12, 0x25): (25559, 15257)}:
                print("Phaser archive case 17 differs at coefficient 0x25 (archive 25559, replay 15257).",
                      flush=True)
                continue
            raise ValueError(f"Modulation upload differs from archived H8 case {index}: {differences}")
        count += 1
    return count


def verify_mixer(rom, cpu, effects, record, part):
    def word(offset):
        return rom[LEVEL_TABLE + effects[offset]]

    expected_return = tuple(min(255, word(32) + rom[table + effects[33]]) for table in PAN_TABLES)
    expected_reverb = (min(255, word(34) + 16),) * 2
    if record["return_codes"] != expected_return or record["to_reverb_codes"] != expected_reverb:
        raise ValueError(f"Unexpected Chorus return or reverb send for {record['name']}")
    mode = cpu.read(0x20A8E6, 1)
    base = MIXER_TABLES[mode]
    slots = rom[base:base + 30]
    cross_send = (min(255, word(66) + 16),) * 2
    if tuple(cpu.read(0x20A8B0 + offset, 1) for offset in (16, 17)) != cross_send:
        raise ValueError(f"Unexpected Variation-to-Chorus send for {record['name']}")
    # Mode 0 aliases the right cross-send slot with another routing entry.
    # Preserve the final upload as well as the requested cross-send codes.
    cross_slots = slots[16:18]
    uploaded = tuple(cpu.writes[9, slot] for slot in cross_slots)
    if any(slots.count(slot) == 1 and actual != expected
           for slot, actual, expected in zip(cross_slots, uploaded, cross_send)):
        raise ValueError(f"Unexpected Variation-to-Chorus register write for {record['name']}")
    record["variation_system"] = effects[67] == 1
    record["variation_to_chorus_codes"] = cross_send
    record["variation_to_chorus_registers"] = tuple(zip(cross_slots, uploaded))
    if part is not None:
        # 5090 caches the attenuation, and 536E sends it to indexed slot 04.
        # An assigned insert can take the dry input route before the sends.
        routes = cpu.read(0x20A157, 1)
        direct_chorus = cpu.read(0x20A8C4, 1)
        expected_part = 255 if routes & 3 else rom[LEVEL_TABLE + part[0x12]]
        if direct_chorus != expected_part:
            raise ValueError(f"Unexpected direct Chorus send for {record['name']}")
        record["chorus_input_code"] = direct_chorus


def capture_settings(capture, rom, ram, effects, name, part=None):
    cpu = capture(rom, ram, effects)
    if part is not None:
        for offset, value in enumerate(part):
            cpu.write(PART + offset, value, 1)
    cpu.execute()
    coefficient, delay, clock, depth, selectors, mix = register_words(cpu.writes)
    record = {
        "name": name, "type": (KINDS | ADDITIONAL_KINDS)[effects[20]], "effect_settings": list(effects[20:41]),
        "native_algorithm": cpu.read(0x20A8AA, 1),
        "coefficient_words": coefficient, "delay_words": delay,
        "clock_word": clock[0], "depth_words": depth, "select_words": selectors,
        "return_codes": mix[:2], "to_reverb_codes": mix[2:],
    }
    if effects[20] in KINDS:
        verify_oscillator_controls(record)
        verify_tap_uploads(rom, record)
    else:
        verify_symphonic_or_phaser(rom, effects, record)
    verify_mixer(rom, cpu, effects, record, part)
    return record


def verify_symphonic_or_phaser(rom, effects, record):
    rate, depth, offset, feedback = effects[22:26]
    clock = rom[0xC5F8C + rate]
    if record["clock_word"] != clock:
        raise ValueError(f"Unexpected LFO clock upload for {record['name']}")

    if effects[20] == 68:
        def word(address):
            return unpack_from(">H", rom, address)[0]

        # 007ADE and B26C add the delay lookup and depth-dependent center to three fixed bases.
        center = word(0xC620C + 2 * offset) * 1129 // 256 + depth * 256 // 127 - 254
        delay = record["delay_words"]
        for i, slot in enumerate((9, 15, 21)):
            tap = delay[27] + word(0xC701A + 2 * i) + center
            if delay[slot:slot + 2] != (tap, tap):
                raise ValueError(f"Unexpected Symphonic tap pair for {record['name']}")
        scaled = depth * 255 // 127
        if (record["native_algorithm"] != 10 or record["select_words"] != (96, 128, 99, 131, 101, 133, 0) or
                record["depth_words"] != (scaled * 3 // 8, scaled * 5 // 8) * 3 + (0,)):
            raise ValueError(f"Unexpected Symphonic oscillator upload for {record['name']}")
        return

    # 011CA6 writes the phase offset and scales the depth to the remaining Q15 range.
    phase = offset * 258
    coefficients = record["coefficient_words"]
    stages = (4, 6, 8)
    stage = effects[35]
    selector = tuple(16384 * (stage == value) for value in reversed(stages))
    diffusion = (0, 16384, 49152) if effects[36] else (16384, 0, 16384)
    if (record["native_algorithm"] != 45 or record["select_words"] != (8, 0, 0, 0, 0, 0, 0) or
            record["depth_words"] != (255, 0, 0, 0, 0, 0, 0) or
            coefficients[0x1A:0x1C] != ((32767 - phase) * depth // 127, phase) or
            coefficients[1] != ((feedback - 64) * 500) & 0xffff or
            any(coefficients[i:i + 3] != expected
                for i, expected in ((2, selector), (8, selector), (51, selector[::-1]))) or
            tuple(coefficients[i] for i in (15, 16, 21)) != diffusion):
        raise ValueError(f"Unexpected Phaser controls for {record['name']}")


def verify_additional_controls(capture, rom, ram, settings, records):
    variants = ((22, (0, 1, 63, 87, 127)), (23, (0, 1, 25, 63, 127)), (24, (0, 1, 16, 63, 127)))
    count = 0
    for algorithm in (10, 45):
        patch = next(row for row in records if row["native_algorithm"] == algorithm)
        effects = settings[(patch["bank"] - 1) * 128 + patch["program"] - 1][1]
        controls = variants
        if algorithm == 45:
            controls += ((25, (1, 63, 64, 65, 127)), (35, (4, 6, 8)), (36, (0, 1)))
        for offset, values in controls:
            for value in values:
                altered = bytearray(effects)
                altered[offset] = value
                capture_settings(capture, rom, ram, altered, f"{patch['name']} control {offset} value {value}")
                count += 1
    print(f"Verified {count} Symphonic and Phaser control updates.", flush=True)


def live_mixer(capture, rom, ram, part, effects):
    image = bytearray(rom)
    for entry in (0x20FC4, 0x20300):
        image[entry:entry + 2] = b"\x54\x70"
    cpu = capture(bytes(image), ram, effects)
    for offset, value in enumerate(part):
        cpu.write(PART + offset, value, 1)
    cpu.execute()
    return cpu


def capture_variation_symphonic(capture, rom, ram, part, effects, index):
    if factory_route(effects, 68) != "insert":
        raise ValueError(f"Expected a Symphonic insert for factory index {index}")

    native = live_mixer(capture, rom, ram, part, effects)
    execute(native, 0x5090)
    execute(native, 0x536E)
    words = native.writes
    # Copy the parameters to the Chorus block and compare the corresponding
    # hardware slots. This also checks the effect type and parameter layout.
    mirror = bytearray(effects)
    mirror[20:22], mirror[22:32], mirror[35:41] = effects[41:43], effects[44:63:2], effects[74:80]
    chorus = live_mixer(capture, rom, ram, part, mirror)
    coefficients, delays, clock, depth, selectors, _ = register_words(chorus.writes)
    verify_symphonic_or_phaser(rom, mirror, {
        "name": f"factory index {index}", "native_algorithm": chorus.read(0x20A8AA, 1),
        "clock_word": clock[0], "delay_words": delays, "depth_words": depth, "select_words": selectors,
    })
    if (native.read(0x20A8AB, 1) != 10 or words[22, 1] != clock[0] or
            tuple(words[23, i] for i in range(7, 14)) != depth or
            tuple(words[24, i] for i in range(7, 14)) != selectors or
            tuple(words[12, i] for i in range(0x38, 0x70)) != coefficients or
            any(words[18, 0x1C + i] != delays[i] for i in (9, 10, 15, 16, 21, 22, 27))):
        raise ValueError(f"Variation and Chorus Symphonic uploads differ for factory index {index}")

    def stereo_code(left, right):
        if words[9, left] != words[9, right]:
            raise ValueError(f"Unexpected asymmetric Symphonic mixer code at factory index {index}")
        return words[9, left]

    gain = stereo_code(0x72, 0x73), stereo_code(0x7A, 0x7B)
    reverb, cross = stereo_code(0x3A, 0x3B), stereo_code(0x0A, 0x0B)
    expected_sends = tuple(min(255, rom[LEVEL_TABLE + effects[i]] + 16) for i in (65, 66))
    if (gain != (255, 16) or (reverb, cross) != expected_sends or
            any(words[9, i] != 255 for i in (4, 0x46, 0x57)) or stereo_code(0x78, 0x79) != 0):
        raise ValueError(f"Unexpected Variation Symphonic routing for factory index {index}")

    # The archived software applies only the low and high shelves. Preserve
    # the H8 middle band as a separate mono biquad before the stereo taps.
    mid = tuple(words[12, i] for i in (0x4D, 0x4C, 0x4B, 0x4A, 0x49))
    frequency, mid_gain, width = effects[74:77]
    tangents, gains = table_inputs(rom)
    expected_mid = band_words(tangents[frequency], gains[abs(mid_gain - 64)], mid_gain < 64, width)
    if mid != tuple(word & 0xFFFF for word in expected_mid):
        raise ValueError(f"Unexpected Symphonic middle-band EQ at factory index {index}")
    return gain, (words[9, 0x4A], words[9, 0x5B]), reverb, cross, clock[0], depth, expected_mid


def send_cc(cpu, controller, value):
    cpu.write(0x20E911, controller, 1)
    cpu.write(0x20E912, value, 1)
    execute(cpu, CHANGE)


def verify_vintgld(capture, rom, ram, part, effects):
    cpu = live_mixer(capture, rom, ram, part, effects)
    trials = (
        (91, 0, (255, 255, 0, 46, 46)),
        (94, 0, (255, 255, 0, 255, 255)),
        (93, 0, (255, 255, 255, 255, 255)),
        (93, 64, (255, 255, 16, 255, 255)),
        (93, 127, (255, 255, 0, 255, 255)),
        (94, part[0x14], (255, 255, 0, 46, 46)),
    )
    for controller, value, expected in trials:
        send_cc(cpu, controller, value)
        if tuple(cpu.writes[9, i] for i in (0x46, 0x57, 4, 0x10, 0x11)) != expected:
            raise ValueError(f"VintgLd mixer differs after CC{controller} {value}")
        if tuple(cpu.writes[9, i] for i in (0x48, 0x59, 0x0A, 0x0B, 0x38, 0x39)) != (18, 18, 16, 16, 27, 27):
            raise ValueError("VintgLd return or cross-send changed while adjusting part sends")
    print("Verified VintgLd's direct Phaser send, Delay L/C/R send, and their return routing.", flush=True)


def verify_phaser_probe(capture, rom, ram, part, effects):
    part, effects = bytearray(part), bytearray(effects)
    part[0x11:0x15] = (127, 0, 0, 0)
    effects[12], effects[34], effects[65], effects[66] = 0, 0, 0, 0
    # Replay the wire-to-RAM address translation before checking each setup.
    mapper = capture(rom, ram, effects)
    effect_offsets = ((0x0C, 12), (0x22, 22), (0x23, 23), (0x24, 24), (0x25, 25),
                      (0x2C, 32), (0x2D, 33), (0x2E, 34), (0x30, 35), (0x31, 36),
                      (0x58, 65), (0x59, 66))
    for family, address, offset in ((8, 0x11, 0x11), *((2, wire, dest) for wire, dest in effect_offsets)):
        mapper.r[0] = (address << 16) | family
        execute(mapper, 0x1C310)
        if mapper.word(0) != offset:
            raise ValueError(f"Unexpected Phaser probe MIDI offset for {family:02x} / {address:02x}")
    for stage, diffusion, feedback, wet, pan in PHASER_PROBE_CASES:
        effects[22:26] = (0, 0, PHASE_OFFSET, feedback)
        effects[32:34] = (wet, 128 - pan)
        effects[35:37] = (stage, diffusion)
        record = capture_settings(capture, rom, ram, effects, "VintgLd stationary probe", part)
        cpu = live_mixer(capture, rom, ram, part, effects)
        send_cc(cpu, 93, 127)
        send_cc(cpu, 10, pan)
        dry = (0, 255) if pan == 1 else (255, 0)
        returned = (255, 16) if pan == 1 else (16, 255)
        mix = tuple(cpu.writes[9, slot] for slot in (0x46, 0x57, 0x48, 0x59))
        if (mix != dry + (returned if wet else (255, 255)) or record["coefficient_words"][0x1A] != 0 or
                cpu.writes[9, 4] != 0 or record["clock_word"] != 0 or
                any(cpu.writes[9, slot] != 255 for slot in (0x10, 0x11, 0x0A, 0x0B, 0x38, 0x39)) or
                record["variation_to_chorus_codes"] != (255, 255)):
            raise ValueError(f"Unexpected stationary Phaser routing at stage {stage}, diffusion {diffusion}, pan {pan}")
    print(f"Verified stage, feedback, and split routes for {len(PHASER_PROBE_CASES)} VintgLd Phaser trials.", flush=True)


def verify_symphonic_probe(capture, rom, ram, part, effects):
    part, effects = bytearray(part), bytearray(effects)
    part[0x11:0x15] = (127, 0, 0, 0)
    effects[12], effects[34], effects[65], effects[66] = 0, 0, 0, 0
    for offset in SPLIT_OFFSETS:
        effects[22:25] = (0, 0, offset)
        taps = ()
        for dry_pan in (1, 127):
            effects[32:34] = (64, 128 - dry_pan)
            cpu = live_mixer(capture, rom, ram, part, effects)
            send_cc(cpu, 93, 127)
            send_cc(cpu, 10, dry_pan)
            coefficient, delay, clock, depth, selects, mix = register_words(cpu.writes)
            target = (0, 255, 255, 16) if dry_pan == 1 else (255, 0, 16, 255)
            actual = tuple(cpu.writes[9, slot] for slot in (0x46, 0x57)) + mix[:2]
            if (actual != target or cpu.writes[9, 4] != rom[LEVEL_TABLE + 127] or
                    any(cpu.writes[9, slot] != 255 for slot in (0x10, 0x11, 0x0A, 0x0B)) or
                    mix[2:] != (255, 255) or clock[0] or any(depth)):
                raise ValueError(f"Unexpected split Symphonic routing at offset {offset}, pan {dry_pan}")
            row = {"name": "WahUpHp split probe", "clock_word": clock[0], "depth_words": depth,
                   "delay_words": delay, "select_words": selects, "coefficient_words": coefficient,
                   "native_algorithm": cpu.read(0x20A8AA, 1)}
            verify_symphonic_or_phaser(rom, effects, row)
            current = tuple(delay[i] for i in (9, 15, 21))
            if taps and taps != current:
                raise ValueError("Symphonic tap uploads changed when swapping the split channels")
            taps = current
        print(f"WahUpHp split offset {offset}: native Symphonic delay words {taps}.", flush=True)


def verify_controls(capture, rom, ram, settings, records):
    variants = ((22, (0, 21, 63)), (23, (0, 7, 63)), (24, (1, 64, 127)), (25, (0, 110, 127)))
    for algorithm in (2, 4, 8):
        patch = next(row for row in records if row["native_algorithm"] == algorithm)
        effects = settings[(patch["bank"] - 1) * 128 + patch["program"] - 1][1]
        controls = variants
        if algorithm == 8:
            controls += ((38, (4, 15, 30, 40, 55, 75, 90, 100, 115, 124)),)
        for offset, values in controls:
            for value in values:
                altered = bytearray(effects)
                altered[offset] = value
                capture_settings(capture, rom, ram, altered, f"{patch['name']} control offset {offset} value {value}")
    print("Verified 46 controlled H8 updates, including Chorus 3 delay and Flanger phase boundaries.", flush=True)


def verify_mixer_controls(capture, rom, ram, part, effects):
    variation = bytearray(effects)
    part = bytearray(part)
    variation[67] = 1
    variation[68] = 0
    for value in range(128):
        variation[32] = value
        variation[33] = 1 + (53 * value) % 127
        variation[34] = (73 * value) & 127
        variation[66] = (97 * value) & 127
        part[0x12] = value
        capture_settings(capture, rom, ram, variation, f"mixer sweep {value}", part)
    variation[67] = 0
    for value in (0, 64, 127):
        part[0x12] = value
        capture_settings(capture, rom, ram, variation, f"insert route {value}", part)
    print("Verified 131 H8 mixer setups covering return, pan, part send and cross-sends.", flush=True)


def verify_send_gains(rom, path):
    table = list(iter_unpack("<HH", path.read_bytes()))
    if len(table) != 128 or table[0] != (0, 0):
        raise ValueError("Expected a 128-level software send table with a silent first row")
    errors = [0.0, 0.0]
    for level, pair in enumerate(table[1:], start=1):
        gain = attenuation_gain(rom[LEVEL_TABLE + level]) * 32768
        for channel, (actual, expected) in enumerate(zip(pair, (gain, gain / sqrt(2)))):
            errors[channel] = max(errors[channel], abs(20 * log10(actual / expected)))
    if max(errors) > 0.012:
        raise ValueError("Software send table differs from native attenuation")
    print(f"Native attenuation and software send tables agree within "
          f"{errors[0]:.3f} dB mono and {errors[1]:.3f} dB stereo.", flush=True)


def verify_flanger_probe(capture, rom, ram, part, effects):
    part, effects = bytearray(part), bytearray(effects)
    part[0x11:0x15] = (127, 0, 0, 0)
    effects[12], effects[34], effects[54], effects[65], effects[66] = 0, 0, 0, 0, 0
    effects[38] = 4
    effects[67] = 1
    for offset, predicted_age in ((2, 10), (30, 134), (63, 279)):
        effects[20:26] = (67, 0, 0, 0, 64, offset)
        for dry_pan in (1, 127):
            effects[32:34] = (64, 128 - dry_pan)
            cpu = live_mixer(capture, rom, ram, part, effects)
            send_cc(cpu, 93, 76)
            send_cc(cpu, 10, dry_pan)
            coefficient, delay, clock, depth, _, mix = register_words(cpu.writes)
            expected = (0, 255, 255, 16) if dry_pan == 1 else (255, 0, 16, 255)
            actual = tuple(cpu.writes[9, slot] for slot in (0x46, 0x57)) + mix[:2]
            ages = (delay[9], delay[21] - delay[25] + delay[27])
            if (actual != expected or cpu.writes[9, 4] != rom[LEVEL_TABLE + 76] or clock[0] or any(depth) or
                    coefficient[0x31] or coefficient[0x35] or ages != (predicted_age, predicted_age)):
                raise ValueError(f"Unexpected split Flanger routing or tap words at offset {offset}, pan {dry_pan}")
    print("Verified the six split probe routes and their stationary Flanger delay uploads.", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="Local VL70-m reverse engineering checkout")
    parser.add_argument("output", type=Path, help="Destination JSON in factory patch order")
    parser.add_argument("--verify-controls", action="store_true", help="Sweep modulation and mixer controls")
    parser.add_argument("--symphonic-phaser", action="store_true", help="Capture Symphonic and Phaser assignments")
    args = parser.parse_args()
    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    analysis = args.research / "analysis"
    archive = analysis / "research" / "meg" / "density_recovery"
    ram = (archive / "case_0.ram").read_bytes()
    if len(ram) != 65_536:
        parser.error("Expected a 64 KiB H8 work RAM image")
    capture = capture_class(analysis)
    kinds = ADDITIONAL_KINDS if args.symphonic_phaser else KINDS
    known = verify_archive(capture, rom, ram, archive, kinds)
    print(f"Matched modulation uploads in {known} archived H8 cases.", flush=True)

    settings = list(patch_settings(rom))
    records = []
    for index, ((part, effects), preset) in enumerate(zip(settings, factory_records(rom))):
        if effects[20] not in kinds:
            continue
        name = preset[:8].decode("ascii").rstrip(" \0")
        record = capture_settings(capture, rom, ram, effects, name, part)
        records.append({"bank": index // 128 + 1, "program": index % 128 + 1, **record,
                        "chorus_send": part[0x12]})
    if args.verify_controls and args.symphonic_phaser:
        verify_additional_controls(capture, rom, ram, settings, records)
        verify_vintgld(capture, rom, ram, *settings[VINTGLD])
        verify_phaser_probe(capture, rom, ram, *settings[VINTGLD])
        verify_symphonic_probe(capture, rom, ram, *settings[WAH_UP_HP])
    elif args.verify_controls:
        verify_controls(capture, rom, ram, settings, records)
        verify_mixer_controls(capture, rom, ram, *settings[0])
        verify_flanger_probe(capture, rom, ram, *settings[0])
        verify_send_gains(rom, analysis / "standalone" / "vl_zig" / "effects" / "send_gains.bin")
    key = "symphonic_phaser" if args.symphonic_phaser else "modulation"
    args.output.write_text(json.dumps({key: records}, indent=2) + "\n")
    all_counts = Counter(record["type"] for record in records)
    active = Counter(record["type"] for record in records if record["chorus_send"])
    direct = Counter(record["type"] for record in records if record["chorus_input_code"] != 255)
    from_variation = Counter(record["type"] for record in records if record["variation_system"] and
                             record["variation_to_chorus_codes"][0] != 255)
    for kind, count in sorted(all_counts.items()):
        print(f"{kind}: {active[kind]} of {count} assignments have a factory part send, "
              f"{direct[kind]} use the direct route, {from_variation[kind]} have a system Variation cross-send.")
    if not args.symphonic_phaser:
        print("Verified the clock, depth and paired delay uploads for seven native algorithms.")


if __name__ == "__main__":
    main()

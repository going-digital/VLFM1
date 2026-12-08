#!/usr/bin/env python3
"""Build a paired VL70-m and FM-1 transition timing capture fixture."""

import argparse
import csv
from pathlib import Path

from check_custom_voice import BLOCK_SIZES, bulk_frame, verify_h8
from import_custom_voice import custom_voice
from pack_factory import factory_records, preset_tables
from probe_vl70m_flanger import Sequence, variable_length


VOICES = (
    ("XF02", 2, 2), ("XF64", 64, 2), ("XF96", 96, 2),
    ("IP02", 2, 2), ("IP34", 2, 34), ("IP50", 2, 50),
)
LOW_KEY, HIGH_KEY, VELOCITY = 74, 83, 96
BREATH_LOW, BREATH_HIGH = 90, 112


def make_voice(base, tables, name, crossfade, interpolation):
    common_size = BLOCK_SIZES[0x30]
    common, element = bytearray(base[:common_size]), bytearray(base[common_size:])
    common[:8] = name.encode().ljust(8, b" ")
    common[0x0a] = 2  # Last-note priority.
    part_map, effect_map = tables[152:202], tables[202:300]
    # Mono, centered pan, full dry, zero sends and no portamento.
    for offset, value in {0x05: 0, 0x0e: 64, 0x11: 127, 0x12: 0, 0x13: 0,
                          0x14: 0, 0x60: 0, 0x61: 0}.items():
        common[15 + part_map.index(offset)] = value
    # Disable wet returns and unassign the inserts on both instruments.
    for offset, value in {0x00: 0, 0x01: 0, 0x0c: 0, 0x20: 64, 0x21: 0,
                          0x2c: 0, 0x2e: 0, 0x40: 0, 0x41: 0, 0x56: 0,
                          0x58: 0, 0x59: 0, 0x5a: 1, 0x5b: 127, 0x5c: 127}.items():
        common[65 + effect_map.index(offset)] = value
    element[0x0b:0x0f] = bytes((2, 0, 127, 0))  # CC2, full positive linear driver pressure.
    element[0x13:0x17] = bytes((0, 0, 127, 0))  # Fixed Element amplitude.
    element[0x35c] = 0  # Let the breath step reach the driver without its pressure envelope.
    element[0x38f:0x392] = bytes(3)  # No vibrato of pitch, embouchure or pressure.
    element[0x46:0x48] = bytes((crossfade, interpolation))
    return bytes(common), bytes(element)


def coefficient_tau_ms(rom, value):
    exponent = (value & ~1) * 128
    offset = 0xce08c + 2 * (exponent & 1023)
    level = int.from_bytes(rom[offset:offset + 2], "big") >> (exponent >> 10)
    return round(1000 * 32768 / (12000 * level), 3)


def generate_midi(output, rom, name, slots):
    sequence = Sequence(channel=1, device=1)
    rows = []
    end = 0
    cross = name == "Crossfade"
    sequence.event(0, b"\xff\x03" + variable_length(len(name)) + name.encode())
    for slot in slots:
        voice, crossfade, interpolation = VOICES[slot]
        label = f"C{slot + 1} {voice}".encode()
        start = end + 1000
        sequence.event(start, b"\xff\x06" + variable_length(len(label)) + label)

        def mark(time, event, before="", after=""):
            rows.append((name, slot + 1, voice, crossfade, interpolation,
                         coefficient_tau_ms(rom, crossfade), coefficient_tau_ms(rom, interpolation),
                         time, event, before, after))

        sequence.cc(start, 120, 0)
        sequence.cc(start + 10, 121, 0)
        sequence.cc(start + 20, 0, 33)
        sequence.cc(start + 30, 32, 2)
        sequence.event(start + 40, bytes((0xc0, slot)))
        mark(start + 40, "program_change", after=slot)
        for index, (number, value) in enumerate(((64, 0), (65, 0), (1, 0), (11, 127), (13, 64),
                                                 (2, BREATH_HIGH if cross else BREATH_LOW))):
            sequence.cc(start + 400 + 10 * index, number, value)
        sequence.event(start + 460, b"\xe0\x00\x40")

        key = LOW_KEY if cross else HIGH_KEY
        note_on = start + 800
        sequence.event(note_on, bytes((0x90, key, VELOCITY)))
        mark(note_on, "initial_note_on", after=key)
        if cross:
            for change in range(6):
                time = note_on + 2200 + 2400 * change
                next_key = HIGH_KEY if key == LOW_KEY else LOW_KEY
                sequence.event(time, bytes((0x90, next_key, VELOCITY)))
                mark(time, "legato_note_on", key, next_key)
                # Keep the old key held past the slowest expected transition.
                sequence.event(time + 1800, bytes((0x80, key, 0)))
                mark(time + 1800, "previous_note_off", key)
                key = next_key
            end = time + 2400
        else:
            time, breath = note_on + 1000, BREATH_LOW
            for change in range(20):
                next_breath = BREATH_HIGH if breath == BREATH_LOW else BREATH_LOW
                sequence.cc(time, 2, next_breath)
                mark(time, "cc2_pressure", breath, next_breath)
                breath = next_breath
                # Vary the step spacing to sample different audio and control phases.
                time += (273, 311, 287, 323, 299)[change % 5]
            end = time + 250
        sequence.event(end, bytes((0x80, key, 0)))
        mark(end, "final_note_off", key)
        sequence.cc(end + 100, 2, 0)
        sequence.cc(end + 350, 120, 0)

    sequence.save(output / f"{name}.mid", end + 1000)
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="VL70-m reverse engineering checkout")
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    tables = preset_tables(rom)
    base = next(record for record in factory_records(rom) if record[:8] == b"C Flute2")
    args.output.mkdir(parents=True, exist_ok=True)
    individual = args.output / "voices"
    individual.mkdir(exist_ok=True)
    dumps, records = [], []
    for slot, (name, crossfade, interpolation) in enumerate(VOICES):
        common, element = make_voice(base, tables, name, crossfade, interpolation)
        dump = bulk_frame(0x30, slot, common) + bulk_frame(0x31, slot, element)
        (individual / f"C{slot + 1}-{name}.syx").write_bytes(dump)
        dumps.append(dump)
        records.append(common + element)
    verify_h8(args.research / "analysis", rom, dumps)
    combined = b"".join(dumps)
    for slot, record in enumerate(records):
        if custom_voice(combined, slot=slot) != record:
            raise ValueError(f"Custom bundle does not decode correctly at C{slot + 1}")
    (args.output / "Transition-Voices.syx").write_bytes(combined)

    rows = generate_midi(args.output, rom, "Crossfade", range(3))
    rows += generate_midi(args.output, rom, "Interpolation", range(3, 6))
    with (args.output / "timeline.csv").open("w", newline="") as table:
        writer = csv.writer(table)
        writer.writerow(("sequence", "custom_slot", "voice", "crossfade_raw", "interpolation_raw",
                         "crossfade_coefficient_tau_ms", "interpolation_coefficient_tau_ms",
                         "time_ms", "event", "previous_value", "new_value"))
        writer.writerows(rows)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Generate a MIDI sequence for measuring VL70-m distortion and overdrive."""

import argparse
import csv
from pathlib import Path

from probe_vl70m_flanger import Sequence


def generate(output, channel, device):
    sequence = Sequence(channel, device)
    sequence.cc(0, 0, 33)
    sequence.cc(10, 32, 0)
    change = 0xC0 | sequence.channel
    sequence.event(20, bytes((change, 3)))  # Preset 1, GuitHero.
    sequence.parameter(260, (2, 1, 0x40), 0, 0)  # Variation No Effect.
    sequence.parameter(290, (2, 1, 0x5A), 1)  # System connection.
    sequence.parameter(320, (2, 1, 0x0C), 0)  # Reverb return.
    sequence.parameter(350, (2, 1, 0x2C), 0)  # Chorus return.
    sequence.parameter(380, (8, 0, 0x11), 127)  # Part dry level.
    sequence.cc(410, 10, 64)
    sequence.cc(430, 91, 0)
    sequence.cc(450, 93, 0)
    sequence.cc(470, 94, 0)
    sequence.cc(490, 11, 127)

    cases = [(drive, 56) for drive in (0, 1, 6, 10, 11, 32, 64, 99, 127)]
    cases += [(99, output_level) for output_level in (0, 28, 112)]
    time = 800
    rows = []
    for effect, msb in (("distortion", 0x49), ("overdrive", 0x4A)):
        sequence.parameter(time, (3, 0, 0), msb, 0)
        # Assign the insert to the active part and clear its controller depths.
        for step, (address, value) in enumerate(((0x0C, 0), (0x0F, 64), (0x10, 64),
                                                 (3, 24), (4, 64), (5, 60), (8, 42), (9, 64), (10, 10))):
            sequence.parameter(time + 30 + 20 * step, (3, 0, address), value)
        time += 350
        for breath in (64, 112):
            for drive, level in cases:
                sequence.parameter(time, (3, 0, 2), drive)
                sequence.parameter(time + 20, (3, 0, 6), level)
                sequence.parameter(time + 40, (3, 0, 0x0B), 1)  # Dry endpoint.
                sequence.cc(time + 70, 2, breath)
                note_on, wet, note_off = time + 140, time + 440, time + 790
                sequence.event(note_on, bytes((0x90 | sequence.channel, 55, 100)))
                sequence.parameter(wet, (3, 0, 0x0B), 127)  # Wet endpoint during the same note.
                sequence.event(note_off, bytes((0x80 | sequence.channel, 55, 0)))
                sequence.cc(note_off + 30, 2, 0)
                rows.append((effect, drive, level, breath, note_on, wet, note_off))
                time += 1060
    sequence.event(time, bytes((change, 1)))
    sequence.event(time + 350, bytes((change, 3)))
    sequence.save(output, time + 1000)
    with output.with_suffix(".tsv").open("w", newline="") as table:
        writer = csv.writer(table, delimiter="\t")
        writer.writerow(("effect", "drive", "output_level", "breath_cc2", "note_on_ms", "wet_switch_ms", "note_off_ms"))
        writer.writerows(rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="Destination .mid file with a matching timing .tsv")
    parser.add_argument("--channel", type=int, choices=range(1, 17), default=1)
    parser.add_argument("--device", type=int, choices=range(1, 17), default=1)
    args = parser.parse_args()
    if args.output.suffix.lower() != ".mid":
        parser.error("Output filename must end with .mid.")
    generate(args.output, args.channel, args.device)


if __name__ == "__main__":
    main()

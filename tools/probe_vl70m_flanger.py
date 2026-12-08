#!/usr/bin/env python3
"""Generate a MIDI sequence for recording isolated VL70-m Flanger controls."""

import argparse
import csv
from pathlib import Path
from struct import pack


def variable_length(value):
    encoded = [value & 127]
    while value > 127:
        value >>= 7
        encoded.append(128 | (value & 127))
    return bytes(reversed(encoded))


class Sequence:
    def __init__(self, channel, device):
        self.channel = channel - 1
        self.device = device - 1
        self.track = bytearray()
        self.time = 0
        # 500 ticks at 120 BPM makes one tick equal one millisecond.
        self.event(0, bytes.fromhex("ff 51 03 07 a1 20"))

    def event(self, time, data):
        self.track.extend(variable_length(time - self.time))
        self.track.extend(data)
        self.time = time

    def cc(self, time, controller, value):
        self.event(time, bytes((0xB0 | self.channel, controller, value)))

    def parameter(self, time, address, *values):
        payload = bytes((0x43, 0x10 | self.device, 0x57, *address, *values, 0xF7))
        self.event(time, b"\xF0" + variable_length(len(payload)) + payload)

    def effect_parameters(self, time, first, *values):
        for offset, value in enumerate(values):
            self.parameter(time + 15 * offset, (2, 1, first + offset), value)

    def save(self, path, end):
        self.event(end, b"\xFF\x2F\x00")
        path.write_bytes(b"MThd" + pack(">IHHH", 6, 0, 1, 500) +
                         b"MTrk" + pack(">I", len(self.track)) + self.track)


def generate(output, channel, device):
    sequence = Sequence(channel, device)
    sequence.cc(0, 0, 33)
    sequence.cc(10, 32, 0)
    sequence.event(20, bytes((0xC0 | sequence.channel, 0)))  # Preset 1, Mad Tube.
    sequence.parameter(260, (2, 1, 0x5A), 1)  # Variation system, so its sends can be muted.
    sequence.parameter(290, (2, 1, 0x56), 0)  # Variation return.
    sequence.effect_parameters(320, 0x58, 0, 0)  # Variation to reverb and chorus.
    sequence.parameter(360, (2, 1, 0x20), 0x43, 0)  # Flanger 1.
    sequence.effect_parameters(400, 0x2C, 64, 64, 0)  # Return, pan, send to reverb.
    sequence.cc(450, 91, 0)
    sequence.cc(470, 93, 76)
    sequence.cc(490, 94, 0)
    sequence.cc(510, 11, 127)
    sequence.parameter(530, (2, 1, 0x0C), 0)  # Reverb return.

    # Rate, depth, feedback, and offset are the native control numbers.
    cases = (
        ("dry-reference", 127, 64, 64, 0, 0, 64, 2, 4),
        ("stationary-offset-2", 0, 64, 64, 0, 0, 64, 2, 4),
        ("stationary-offset-30", 0, 64, 64, 0, 0, 64, 30, 4),
        ("stationary-offset-63", 0, 64, 64, 0, 0, 64, 63, 4),
        ("stationary-feedback", 0, 64, 64, 0, 0, 110, 30, 4),
        ("split-dry-left-offset-2", 127, 1, 127, 0, 0, 64, 2, 4),
        ("split-dry-right-offset-2", 127, 127, 1, 0, 0, 64, 2, 4),
        ("split-dry-left", 127, 1, 127, 0, 0, 64, 30, 4),
        ("split-dry-right", 127, 127, 1, 0, 0, 64, 30, 4),
        ("split-dry-left-offset-63", 127, 1, 127, 0, 0, 64, 63, 4),
        ("split-dry-right-offset-63", 127, 127, 1, 0, 0, 64, 63, 4),
        ("sweep-phase-180", 0, 64, 64, 32, 77, 64, 2, 4),
        ("sweep-phase-45", 0, 64, 64, 32, 77, 64, 2, 77),
        ("dry-repeat", 127, 64, 64, 0, 0, 64, 2, 4),
    )
    part = (8, 0)
    notes = []
    for index, (name, dry, pan, chorus_pan, rate, depth, feedback, offset, phase) in enumerate(cases):
        start = 1000 + 6500 * index
        sequence.cc(start, 2, 0)
        sequence.parameter(start + 20, (*part, 0x11), dry)
        sequence.effect_parameters(start + 60, 0x2C, 0 if name.startswith("dry-") else 64, chorus_pan)
        sequence.effect_parameters(start + 100, 0x22, rate, depth, feedback, offset)
        sequence.parameter(start + 180, (2, 1, 0x33), phase)
        # Refresh the live mixer after changing the effect block.
        sequence.cc(start + 210, 93, 0)
        sequence.cc(start + 230, 93, 76)
        sequence.cc(start + 250, 10, pan)
        for delay, key in ((500, 48), (3200, 55)):
            note_on = start + delay
            note_off = note_on + 1950
            sequence.cc(note_on - 60, 2, 100)
            sequence.event(note_on, bytes((0x90 | sequence.channel, key, 100)))
            sequence.event(note_off, bytes((0x80 | sequence.channel, key, 0)))
            sequence.cc(note_off + 30, 2, 0)
            notes.append((name, note_on, note_off, key, dry, pan, chorus_pan, rate, depth, feedback, offset, phase))

    end = 1000 + 6500 * len(cases)
    # Reload the factory voice's working settings by switching away and back.
    sequence.event(end, bytes((0xC0 | sequence.channel, 1)))
    sequence.event(end + 350, bytes((0xC0 | sequence.channel, 0)))
    sequence.save(output, end + 1000)
    with output.with_suffix(".tsv").open("w", newline="") as table:
        writer = csv.writer(table, delimiter="\t")
        writer.writerow(("case", "note_on_ms", "note_off_ms", "note", "dry", "part_pan", "chorus_pan",
                         "rate", "depth", "feedback", "delay_offset", "phase"))
        writer.writerows(notes)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="Destination .mid file. A matching .tsv holds the note timings.")
    parser.add_argument("--channel", type=int, choices=range(1, 17), default=1)
    parser.add_argument("--device", type=int, choices=range(1, 17), default=1)
    args = parser.parse_args()
    if args.output.suffix.lower() != ".mid":
        parser.error("Output filename must end with .mid.")
    generate(args.output, args.channel, args.device)


if __name__ == "__main__":
    main()

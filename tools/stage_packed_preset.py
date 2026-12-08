#!/usr/bin/env python3
"""Replace the raw-record lookup in a staged copy of the recovered preset loader."""

from pathlib import Path
import sys


def stage(source, destination):
    original = """        const base: usize = if (bank == 0) 0x4b048 else 0x7b748;
        const record = rom[base + @as(usize, program) * record_size ..][0..record_size];"""
    packed = """        var scratch: [8 * record_size]u8 = undefined;
        const record = try @import("packed_preset.zig").load(bank, program, &scratch);"""
    code = source.read_text()
    if code.count(original) != 1:
        raise ValueError("The recovered preset loader changed. Update the packed-record seam.")
    destination.write_text(code.replace(original, packed))


if __name__ == "__main__":
    stage(Path(sys.argv[1]), Path(sys.argv[2]))

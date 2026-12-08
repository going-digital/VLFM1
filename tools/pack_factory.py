#!/usr/bin/env python3
"""Pack the local VL70-m factory records into indexed LZ4 blocks."""

import argparse
import ctypes
import ctypes.util
import hashlib
from pathlib import Path
import struct


ROM_HASH = "854bad60d6168c265016d6fa94ccf616c871fef63257582daa3ee4c314ccfe84"
BANK_START = 0x4B048
PATCH_BYTES = 0x60E
PATCH_COUNT = 256
PATCHES_PER_BLOCK = 8
PATCH_GROUP_SIZES = (4, 8)


def xg_voices(rom):
    programs = rom[0x4977E:0x497FE]
    if sorted(index for index in programs if index != 255) != list(range(62)):
        raise ValueError("Unexpected VL-XG program directory")

    def voice(variation, index):
        offset = 0x4981A + 2 * (62 * variation + index)
        flags, program = rom[offset:offset + 2]
        if (flags & 0x0F) > 1 or program >= 128 or (flags & 0x20 and not flags & 0x10):
            raise ValueError("VL-XG entry does not fit the factory voice directory")
        return flags, 128 * (flags & 0x0F) + program

    for program, index in enumerate(programs):
        if index == 255:
            continue
        flags, default = voice(0, index)
        if not flags & 0x10:
            raise ValueError("Missing VL-XG base voice")
        entries = [voice(variation, index) for variation in range(8)]
        alternate_mask = sum(1 << slot for slot, (flags, _) in enumerate(entries) if flags & 0x20)
        yield program, alternate_mask, tuple(target if flags & 0x10 else default for flags, target in entries)


def preset_tables(rom):
    """Extract the fields in struct fmpm_preset_tables order."""
    ranges = (
        (0xCABBE, 108), (0xCAC2A, 29), (0xCCF29, 15), (0xCCF38, 50),
        (0xCCF6A, 77), (0xCCFB7, 21), (0xCD070, 69 * 12),
    )
    return b"".join(rom[offset:offset + size] for offset, size in ranges)


def envelope_tables(rom):
    return rom[0xCE08C:0xCE88C] + rom[0xDF92C:0xDFA2C]


def coefficient_tables(rom):
    images = b"".join(rom[base + 1024:base + 1536] for base in (0xD4F12, 0xD5D1A, 0xD6B22))
    return images + rom[0xD11A6:0xD4CA6]


def modulation_tables(rom):
    return rom[0xCE98C:0xCEA8C] + rom[0xDFDF0:0xDFE70]


def lfo_tables(rom):
    return b"".join(rom[begin:end] for begin, end in (
        (0xCEA8C, 0xCF536), (0xCF536, 0xD0536), (0xD0536, 0xD0636),
        (0xDFA2C, 0xDFB2C), (0xDFB2C, 0xDFBAC), (0xE3070, 0xE309E),
    ))


def voice_tables(rom):
    return b"".join(rom[begin:end] for begin, end in (
        (0xCE88C, 0xCE98C), (0xD4D84, 0xD4E84), (0xCD830, 0xCD88C),
        (0xCD88C, 0xCE08C),
    ))


def synth_tables(rom):
    return b"".join((
        preset_tables(rom), envelope_tables(rom), coefficient_tables(rom), modulation_tables(rom),
        rom[0xDFE70:0xE2F70], lfo_tables(rom), voice_tables(rom), rom[0xE2F70:0xE3070],
        rom[0xD0E9E:0xD10A0],
    ))


def factory_records(rom):
    if hashlib.sha256(rom).hexdigest() != ROM_HASH:
        raise ValueError("Expected the supported byte-swapped VL70-m ROM revision")
    for start in range(BANK_START, BANK_START + PATCH_COUNT * PATCH_BYTES, PATCH_BYTES):
        yield rom[start:start + PATCH_BYTES]


def pack(rom, library, *, group_size=PATCHES_PER_BLOCK):
    return pack_records(list(factory_records(rom)), library, group_size=group_size)


def pack_records(records, library, *, group_size=PATCHES_PER_BLOCK):
    if group_size not in PATCH_GROUP_SIZES:
        raise ValueError("Factory banks use groups of four or eight voices")
    if len(records) != PATCH_COUNT or any(len(record) != PATCH_BYTES for record in records):
        raise ValueError("Expected 256 complete VL70-m preset records")
    lz4 = ctypes.CDLL(library)
    compress = lz4.LZ4_compress_HC
    compress.argtypes = (
        ctypes.c_char_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_int, ctypes.c_int
    )
    compress.restype = ctypes.c_int
    lz4.LZ4_compressBound.argtypes = (ctypes.c_int,)
    lz4.LZ4_compressBound.restype = ctypes.c_int
    buffer = ctypes.create_string_buffer(
        lz4.LZ4_compressBound(group_size * PATCH_BYTES)
    )

    offsets = [0]
    blocks = bytearray()
    for start in range(0, PATCH_COUNT, group_size):
        group = b"".join(records[start:start + group_size])
        size = compress(group, buffer, len(group), len(buffer), 12)
        if size <= 0:
            raise RuntimeError(f"Could not compress factory records starting at {start}")
        blocks.extend(buffer.raw[:size])
        offsets.append(len(blocks))
    return struct.pack(f"<{len(offsets)}I", *offsets) + blocks


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--group-size", type=int, choices=PATCH_GROUP_SIZES, default=PATCHES_PER_BLOCK,
                        help="Factory voices per LZ4 block (default: 8)")
    parser.add_argument("--preset-tables", type=Path, help="Also write the C preset loader's tables")
    parser.add_argument("--envelope-tables", type=Path, help="Also write the C envelope controller's tables")
    parser.add_argument("--coefficient-tables", type=Path, help="Also write the C DSP coefficient tables")
    parser.add_argument("--modulation-tables", type=Path, help="Also write the C controller response tables")
    parser.add_argument("--pitch-tables", type=Path, help="Also write the C pitch compensation table")
    parser.add_argument("--lfo-tables", type=Path, help="Also write the C vibrato and filter tables")
    parser.add_argument("--voice-tables", type=Path, help="Also write the C voice coefficient tables")
    parser.add_argument("--motion-tables", type=Path, help="Also write the C growl rate table")
    parser.add_argument("--synth-tables", type=Path, help="Write all renderer tables in one image")
    parser.add_argument("--lz4-library", help="Path to liblz4 if it is outside the system library search")
    args = parser.parse_args()
    library = args.lz4_library or ctypes.util.find_library("lz4")
    if not library:
        parser.error("liblz4 was not found. Pass its path with --lz4-library.")
    try:
        rom = args.rom.read_bytes()
        bank = pack(rom, library, group_size=args.group_size)
        args.output.write_bytes(bank)
        if args.preset_tables:
            args.preset_tables.write_bytes(preset_tables(rom))
        if args.envelope_tables:
            args.envelope_tables.write_bytes(envelope_tables(rom))
        if args.coefficient_tables:
            args.coefficient_tables.write_bytes(coefficient_tables(rom))
        if args.modulation_tables:
            args.modulation_tables.write_bytes(modulation_tables(rom))
        if args.pitch_tables:
            args.pitch_tables.write_bytes(rom[0xDFE70:0xE2F70])
        if args.lfo_tables:
            args.lfo_tables.write_bytes(lfo_tables(rom))
        if args.voice_tables:
            args.voice_tables.write_bytes(voice_tables(rom))
        if args.motion_tables:
            args.motion_tables.write_bytes(rom[0xE2F70:0xE3070])
        if args.synth_tables:
            args.synth_tables.write_bytes(synth_tables(rom))
    except (OSError, ValueError, RuntimeError) as error:
        parser.exit(1, f"{error}\n")
    print(f"{PATCH_COUNT} factory records: {len(bank):,} bytes including index")


if __name__ == "__main__":
    main()

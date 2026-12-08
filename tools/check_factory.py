#!/usr/bin/env python3
"""Compare every firmware-decoded voice against the original VL70-m ROM."""

import argparse
import ctypes
import os
from pathlib import Path
import shlex
import struct
import subprocess
import tempfile

from pack_factory import PATCH_BYTES, PATCH_COUNT, PATCHES_PER_BLOCK, PATCH_GROUP_SIZES, factory_records


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom", type=Path)
    parser.add_argument("packed", type=Path)
    parser.add_argument("--group-size", type=int, choices=PATCH_GROUP_SIZES, default=PATCHES_PER_BLOCK,
                        help="Factory voices per LZ4 block (default: 8)")
    args = parser.parse_args()
    firmware = Path(__file__).resolve().parents[1] / "firmware"
    with tempfile.TemporaryDirectory() as temporary:
        library = Path(temporary) / "patch_bank.so"
        subprocess.run(
            [
                *shlex.split(os.environ.get("CC", "cc")), "-std=c11", "-Wall",
                "-Wextra", "-Werror", "-Wconversion", "-fPIC", "-shared",
                f"-DFMPM_PATCH_GROUP_COUNT={args.group_size}",
                str(firmware / "patch_bank.c"), "-o", str(library),
            ],
            check=True,
        )
        check(ctypes.CDLL(str(library)), args.rom.read_bytes(), args.packed.read_bytes(), args.group_size)
    print(f"All {PATCH_COUNT} records are byte-identical. Malformed inputs rejected.")


def check(library, rom, packed, group_size):
    group_bytes = group_size * PATCH_BYTES

    class PatchCache(ctypes.Structure):
        _fields_ = [("data", ctypes.c_uint8 * group_bytes), ("group", ctypes.c_uint8)]

    read = library.fmpm_patch_read
    read.argtypes = (
        ctypes.c_char_p, ctypes.c_size_t, ctypes.c_uint, ctypes.c_uint, ctypes.c_void_p
    )
    read.restype = ctypes.c_void_p
    scratch = ctypes.create_string_buffer(group_bytes)
    records = list(factory_records(rom))
    cached = library.fmpm_patch_read_cached
    cached.argtypes = (*read.argtypes[:-1], ctypes.POINTER(PatchCache))
    cached.restype = ctypes.c_void_p
    cache = PatchCache()
    for slot, expected in enumerate(records):
        bank, program = divmod(slot, 128)
        record = read(packed, len(packed), bank, program, scratch)
        cached_record = cached(packed, len(packed), bank, program, ctypes.byref(cache))
        if (not record or ctypes.string_at(record, PATCH_BYTES) != expected or
                not cached_record or ctypes.string_at(cached_record, PATCH_BYTES) != expected or
                cache.group != slot // group_size + 1):
            raise RuntimeError(f"Patch mismatch at bank {bank}, program {program}")

    def rejected(data, bank=0, program=0):
        if read(data, len(data), bank, program, scratch):
            raise RuntimeError("Decoder accepted invalid patch input")

    # Vary every prefix length of a valid pack. This includes a partial index
    # and a valid index pointing to data beyond the end of the buffer.
    index_slots = PATCH_COUNT // group_size + 1
    for length in range(4 * index_slots + 16):
        rejected(packed[:length])
    rejected(packed[:-1])
    rejected(packed, bank=2)
    rejected(packed, program=128)
    bad_index = bytearray(packed)
    struct.pack_into("<I", bad_index, 4, len(packed))
    rejected(bytes(bad_index))

    # A tiny indexed payload lets malformed LZ4 reach the block decoder.
    for payload in (b"\xf0", b"\x20a", b"\x00\x00\x00", b"\x00\x01\x00", b"\x10a", b"\x1fa\x01\x00\xff"):
        index = struct.pack(f"<{index_slots}I", 0, *([len(payload)] * (index_slots - 1)))
        rejected(index + payload)

    # A failed decode may already have overwritten part of the previous group.
    end = struct.unpack_from("<I", packed, 4)[0]
    start = 4 * index_slots
    broken = b"\x20xy\x00\x00"  # Two literals followed by an invalid zero-distance match.
    index = struct.pack(f"<{index_slots}I", 0, end, *([end + len(broken)] * (index_slots - 2)))
    packed = index + packed[start:start + end] + broken
    cache = PatchCache()
    if not cached(packed, len(packed), 0, 0, ctypes.byref(cache)) or cache.group != 1:
        raise RuntimeError("Could not warm the cache for the malformed-block check")
    if cached(packed, len(packed), 0, group_size, ctypes.byref(cache)) or cache.group != 0:
        raise RuntimeError("Cache survived a failed decode that modified its buffer")
    record = cached(packed, len(packed), 0, 0, ctypes.byref(cache))
    if not record or ctypes.string_at(record, PATCH_BYTES) != records[0]:
        raise RuntimeError("Cache did not recover the previous group after a failed decode")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Audit reverb coverage and verify reduced delay RAM against the reference schedule."""

import argparse
from collections import Counter
from pathlib import Path
from struct import unpack_from

from pack_factory import factory_records, preset_tables


REFERENCED_RING = 131_072
CANDIDATE_RINGS = (8192, 16_384, 32_768, 65_536, REFERENCED_RING)


def bank_records(path, magic):
    prefix = 12
    data = path.read_bytes()
    if len(data) < prefix or data[:8] != magic:
        raise ValueError(f"Bad bank header in {path}")
    count, = unpack_from("<I", data, 8)
    if not count or (len(data) - prefix) % count:
        raise ValueError(f"Bad bank length in {path}")
    size = (len(data) - prefix) // count
    return [data[start:start + size] for start in range(prefix, len(data), size)]


def patch_settings(rom):
    tables = preset_tables(rom)
    part_map = tables[152:202]
    effect_map = tables[202:300]
    for record in factory_records(rom):
        part = bytearray(tables[:108])
        effects = bytearray(104)
        for destination, value in zip(part_map, record[15:65]):
            part[destination] = value
        for destination, value in zip(effect_map, record[65:163]):
            effects[destination] = value
        yield part, bytes(effects)


def allpass_accesses(mask, stage):
    if mask & (1 << stage):
        yield "read", (0, 11, 1, 16, 6, 17)[stage]
    yield "write", (7, 15, 9, 20, 13, 22)[stage]


def reverb_accesses(mask, feedback_lines, late_weights):
    # Match effects/native_reverb.zig, including writes from disabled allpasses.
    yield "write", 27
    yield "read", 8
    yield from allpass_accesses(mask, 0)
    yield from allpass_accesses(mask, 1)
    for read, write in zip((29, 31, 38, 39, 40, 41)[:feedback_lines],
                           (36, 37, 44, 45, 46, 47)[:feedback_lines]):
        yield "read", read
        yield "write", write
    for read, gain in zip((21, 32, 23, 33, 24, 34, 25, 35, 26, 42, 28, 43), late_weights):
        if gain:
            yield "read", read
    for read in (2, 12, 3, 14, 4, 18, 5, 19):
        yield "read", read
    for stage in range(2, 6):
        yield from allpass_accesses(mask, stage)


def read_dependencies(offsets, accesses, ring):
    writes = [(order, offsets[slot]) for order, (action, slot) in enumerate(accesses) if action == "write"]
    dependencies = []
    for order, (action, slot) in enumerate(accesses):
        if action != "read":
            continue
        # At sample t the cursor descends by one. A write at t - delay
        # reaches this read when delay = read_offset - write_offset modulo N.
        candidates = []
        for write_order, offset in writes:
            delay = (offsets[slot] - offset) % ring
            if delay == 0 and write_order > order:
                delay = ring
            candidates.append((delay, -write_order))
        # The latest write wins when several stores hit the same cell.
        dependencies.append(min(candidates))
    return dependencies


def smallest_equivalent_ring(record):
    if len(record) != 296 or record[0] > 4 or record[1] > 63:
        raise ValueError("Unsupported native reverb record")
    offsets = unpack_from("<48H", record, 196)
    coefficients = unpack_from("<96h", record, 4)
    # The first four stereo late pickups use unity. The remaining pairs
    # can be muted by their bank coefficients and don't constrain the ring.
    late_weights = (1,) * 8 + tuple(coefficients[i] for i in (0x4D, 0x5E, 0x4E, 0x5F))
    lines = 6 if offsets[46] and offsets[47] else 4
    accesses = list(reverb_accesses(record[1], lines, late_weights))
    reference = read_dependencies(offsets, accesses, REFERENCED_RING)
    for samples in CANDIDATE_RINGS:
        if read_dependencies(offsets, accesses, samples) == reference:
            return samples


def packed_history_samples(record):
    offsets = unpack_from("<48H", record, 196)
    lines = 6 if offsets[46] and offsets[47] else 4
    # The C kernel evaluates the zero-weight late taps as well.
    accesses = list(reverb_accesses(record[1], lines, (1,) * 12))
    capacities = {}
    read_orders = (i for i, (action, _) in enumerate(accesses) if action == "read")
    for read, (age, reverse_write) in zip(read_orders, read_dependencies(offsets, accesses, 32768)):
        write = -reverse_write
        distance = age + (write < read)
        capacities[write] = max(capacities.get(write, 0), distance)
    return sum(capacities.values())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="Local VL70-m reverse engineering checkout")
    args = parser.parse_args()
    try:
        rom = (args.research / "vl70m_swapped.bin").read_bytes()
        effects_dir = args.research / "analysis" / "standalone" / "vl_zig" / "effects"
        demo_banks = bank_records(effects_dir / "demo_configurations.bin", b"MEGDEMO1")
        reverb_banks = bank_records(effects_dir / "native_reverb.bin", b"DENSITY2")
        if len(reverb_banks) != len(demo_banks) * 5:
            raise ValueError("Expected five native reverb records per demo bank")
        captured_settings = {record[:16] for record in demo_banks}
        sizes = Counter(smallest_equivalent_ring(record) for record in reverb_banks)
        reverb = matched = variation_inserts = distortion_inserts = 0
        for part, effects in patch_settings(rom):
            if effects[0] and effects[12] and part[0x13]:
                reverb += 1
                matched += effects[:16] in captured_settings
            variation_inserts += effects[67:69] == b"\0\0"
            distortion_inserts += effects[92] == 0
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")

    print(f"Active reverb on {reverb} factory voices. {matched} match captured settings.")
    print(f"Variation insertion on {variation_inserts}; distortion insertion on {distortion_inserts}.")
    for samples, count in sorted(sizes.items()):
        print(f"{count} captured banks: {samples:,} float samples ({samples * 4:,} bytes) "
              "in the smallest equivalent tested ring.")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Join a Yamaha VL70-m Custom voice's two SysEx bulk blocks for desktop playback."""

import argparse
from pathlib import Path

from pack_factory import PATCH_BYTES


BLOCK_SIZES = {0x30: 0xA3, 0x31: 0x56B}


def custom_blocks(stream):
    # MIDI realtime messages may be interleaved anywhere in a raw SysEx stream.
    data = bytes(byte for byte in stream if byte < 0xF8)
    offset = 0
    while offset < len(data):
        if data[offset] != 0xF0:
            raise ValueError(f"Expected a raw SysEx frame at byte {offset + 1}")
        end = data.find(b"\xf7", offset + 1)
        if end == -1:
            raise ValueError("Truncated SysEx frame")
        body = data[offset + 1:end]
        if any(byte >= 128 for byte in body):
            raise ValueError("Unexpected status byte inside a SysEx frame")
        offset = end + 1
        if len(body) < 6 or body[0] != 0x43 or body[1] >= 0x10 or body[2] != 0x57:
            continue
        region = body[5]
        if region not in BLOCK_SIZES:
            continue
        if len(body) < 9 or body[6] != 0 or body[7] >= 6:
            raise ValueError(f"Invalid destination in Custom bulk region {region:02x}")
        size = 128 * body[3] + body[4]
        payload = body[8:-1]
        if size != BLOCK_SIZES[region] or len(payload) != size:
            raise ValueError(f"Wrong bulk length in Custom bulk region {region:02x}")
        if sum(body[3:]) & 0x7f:
            raise ValueError(f"Checksum mismatch in Custom bulk region {region:02x}")
        yield body[1], body[7], region, payload


def custom_voice(stream, slot=None, device=None):
    voices = {}
    for frame_device, frame_slot, region, payload in custom_blocks(stream):
        if (slot is not None and frame_slot != slot) or (device is not None and frame_device != device):
            continue
        blocks = voices.setdefault((frame_device, frame_slot), {})
        if region in blocks and blocks[region] != payload:
            raise ValueError(f"Conflicting Custom blocks for device {frame_device + 1}, slot {frame_slot + 1}")
        blocks[region] = payload
    if len(voices) != 1:
        raise ValueError("Expected one Custom voice. Use --slot and --device to select from a multi-voice dump.")
    (frame_device, frame_slot), blocks = next(iter(voices.items()))
    if blocks.keys() != BLOCK_SIZES.keys():
        raise ValueError(f"Device {frame_device + 1}, slot {frame_slot + 1} needs both Common and Element blocks")
    record = blocks[0x30] + blocks[0x31]
    if len(record) != PATCH_BYTES:
        raise ValueError("Custom block lengths disagree with the preset record format")
    return record


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path, help="Raw .syx file with Yamaha Custom bulk blocks")
    parser.add_argument("output", type=Path, help="Binary voice record for the C desktop renderer")
    parser.add_argument("--slot", type=int, choices=range(1, 7), help="Yamaha Custom slot, numbered from 1")
    parser.add_argument("--device", type=int, choices=range(1, 17), help="Yamaha device number, numbered from 1")
    args = parser.parse_args()
    try:
        record = custom_voice(args.input.read_bytes(), None if args.slot is None else args.slot - 1,
                              None if args.device is None else args.device - 1)
        with args.output.open("xb") as file:
            file.write(record)
    except (ValueError, OSError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()

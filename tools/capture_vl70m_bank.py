#!/usr/bin/env python3
"""Capture all preset voices from a VL70-m through a raw serial MIDI bridge."""

import argparse
import json
import math
from pathlib import Path
import time


LAYOUT = json.loads((Path(__file__).resolve().parents[1] / "docs/midi-bank-layout.json").read_text())


def receive(port, prefix, block, timeout):
    """Keep all payload bytes, including bytes a MIDI driver would treat as status."""
    deadline = time.monotonic() + timeout
    pending = bytearray()
    expected = bytes(block["address"])
    size = block["size"]
    while time.monotonic() < deadline:
        pending.extend(port.read(port.in_waiting or 1))
        start = pending.find(prefix)
        if start == -1:
            del pending[:-(len(prefix) - 1)]
            continue
        del pending[:start]
        if len(pending) < 9:
            continue
        count = pending[4] * 128 + pending[5]
        if count != size or pending[6:9] != expected:
            del pending[0]
            continue
        if len(pending) < size + 11:
            continue
        frame = bytes(pending[:size + 11])
        if frame[-1] == 0xf7 and frame[-2] <= 127 and sum(frame[4:-1]) % 128 == 0:
            return frame
        raise ValueError(f"malformed MIDI reply for {expected.hex(' ')}")
    raise TimeoutError(f"no complete MIDI reply for {expected.hex(' ')}")


def capture(port, channel, device, timeout):
    prefix = bytes((0xf0, 0x43, device, 0x57))
    requests = [bytes((0xf0, 0x43, 0x20 | device, 0x57, *block["address"], 0xf7)) for block in LAYOUT]
    # Read the Common Part first to confirm the recall before capturing the
    # rest of the current voice. Write frames in the shared file layout order.
    order = (1, 0, *range(2, len(LAYOUT)))
    port.reset_input_buffer()
    result = bytearray()
    for bank in range(2):
        for program in range(128):
            try:
                port.write(bytes((0xb0 | channel, 0, 33, 0xb0 | channel, 32, bank, 0xc0 | channel, program)))
                port.flush()
                time.sleep(0.15)
                frames = [None] * len(LAYOUT)
                for index in order:
                    port.write(requests[index])
                    port.flush()
                    frame = receive(port, prefix, LAYOUT[index], timeout)
                    if index == 1 and frame[10:13] != bytes((33, bank, program)):
                        raise ValueError("the returned Common Part points to a different preset")
                    frames[index] = frame
                result.extend(b"".join(frames))
            except (TimeoutError, ValueError) as error:
                raise ValueError(f"Preset {bank + 1}:{program + 1}: {error}") from error
            if (program + 1) % 16 == 0:
                print(f"Captured Preset {bank + 1}, programs 1–{program + 1}", flush=True)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", help="Raw 31,250 baud serial bridge device")
    parser.add_argument("output", type=Path, help="New raw .syx file")
    parser.add_argument("--channel", type=int, choices=range(1, 17), default=1)
    parser.add_argument("--device", type=int, choices=range(1, 17), default=1)
    parser.add_argument("--timeout", type=float, default=5)
    args = parser.parse_args()
    if args.output.exists():
        parser.error("Choose a new output file.")
    if not math.isfinite(args.timeout) or args.timeout <= 0:
        parser.error("Choose a positive timeout.")
    try:
        import serial
    except ImportError:
        parser.error("Install pyserial in your Python environment.")
    try:
        with serial.Serial(args.port, 31250, timeout=0.05, write_timeout=2) as port:
            bank = capture(port, args.channel - 1, args.device - 1, args.timeout)
        with args.output.open("xb") as output:
            output.write(bank)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    print(f"Saved 256 preset dumps to {args.output}")


if __name__ == "__main__":
    main()

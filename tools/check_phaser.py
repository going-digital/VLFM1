#!/usr/bin/env python3
"""Compare the C Phaser kernel against Yamaha's archived scalar software."""

import argparse
import ctypes
import hashlib
import math
import os
from pathlib import Path
import random
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory


ENGINE_HASH = "dd07a05680666ca6543074530ece7099ed068d4d36e8ded69149a72ecde9548c"
PROJECT = Path(__file__).resolve().parent.parent
FRAMES = 128
BLOCKS = 256
CONFIG_SLOTS = (
    *range(0x6D, 0x79),                         # Input filters
    0xA2, 0xA6, 0x84, 0x85, 0x9F,               # Dry gains and all-pass input matrix
    0x7B, 0x7C, 0x7D, 0x7E, 0x7F, 0x80,         # All-pass pickups
    0x86, 0x87, 0xA0, 0xA1,                     # Feedback matrix
    0xA3, 0xA4, 0xA5, 0xA7,                     # Wet returns
    0x82, 0x9D, 0x83, 0x9E,                     # LFO bias and depth
)


def configuration(oracle):
    base = oracle.read32(oracle.state + 0x5C)
    coefficients = [oracle.u.mem_read(base + 16 * slot, 4) for slot in CONFIG_SLOTS]
    return b"".join(coefficients) + bytes(oracle.u.mem_read(oracle.state + 0x2CC, 8))


def kernels(directory):
    result = []
    for name, extra in (("scalar", []), ("float", ["-DFMPM_PHASER_FLOAT"])):
        output = directory / (name + ".so")
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-shared", "-fPIC", "-ffp-contract=off",
                        *extra, PROJECT / "firmware" / "phaser.c", "-o", output], check=True)
        library = ctypes.CDLL(str(output))
        process = library.fmpm_phaser_process
        process.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_uint, ctypes.c_void_p]
        process.restype = None
        result.append(process)
    return result


def verify_case(oracle, scalar, binary32, kind, controls):
    oracle.controller()
    oracle.control_call(0x28F80, 1, kind)
    for offset, value in controls:
        oracle.control_call(0x29040, offset, value)
    config = configuration(oracle)
    states = [ctypes.create_string_buffer(76) for _ in range(2)]
    random_source = random.Random(0x50484153)
    errors = peak = 0.0
    for block in range(BLOCKS):
        inputs = [random_source.randrange(-32768, 32768) if block > 1 else 0 for _ in range(2 * FRAMES)]
        if block == 0:
            inputs[0], inputs[FRAMES + 7] = 20000, -10000
        oracle.u.mem_write(oracle.buses + 0xC00, struct.pack("<256f", *inputs))
        oracle.call(0x247A0)
        left, right = (struct.unpack("<128f", oracle.u.mem_read(oracle.buses + offset, 512))
                       for offset in (0xC00, 0xE00))
        expected = [v for frame in zip(left, right) for v in frame]
        reference_state = b"".join(oracle.u.mem_read(oracle.state + offset, length) for offset, length in
                                   ((0x250, 12), (0x244, 12), (0x25C, 48), (0x298, 4)))
        for index, process in enumerate((scalar, binary32)):
            output = (ctypes.c_float * (2 * FRAMES))(*(v for pair in zip(inputs[:FRAMES], inputs[FRAMES:]) for v in pair))
            for start in range(0, FRAMES, 37):
                process(states[index], config, min(37, FRAMES - start), ctypes.byref(output, 8 * start))
            if index == 0:
                if bytes(output) != struct.pack("<256f", *expected) or bytes(states[0]) != reference_state:
                    raise ValueError(f"Scalar Phaser differs in software subtype {kind}, controls {controls}, block {block}")
            else:
                for a, b in zip(output, expected):
                    error = abs(a - b) / 32768
                    if not math.isfinite(error):
                        raise ValueError("Non-finite binary32 Phaser output")
                    errors += error * error
                    peak = max(peak, error)
    return math.sqrt(errors / (2 * FRAMES * BLOCKS)), peak


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="Local VL70-m reverse engineering checkout")
    parser.add_argument("engine", type=Path, help="Local syxg50-engine.bin from the research archive")
    args = parser.parse_args()
    with args.engine.open("rb") as engine:
        if hashlib.file_digest(engine, "sha256").hexdigest() != ENGINE_HASH:
            parser.error("Expected the S-YXG50 engine used by the VL70-m research project")
    sys.path.insert(0, str(args.research / "analysis" / "scripts"))
    from syxg_effects_runtime import Effects, pe_image

    image = pe_image(args.engine)
    variants = ((), ((0, 48), (2, 48), (3, 48), (7, 48), (9, 48)),
                ((0, 127), (1, 85), (2, 90), (3, 80), (9, 90)))
    levels = []
    with TemporaryDirectory(prefix="fmpm-phaser-") as folder:
        scalar, binary32 = kernels(Path(folder))
        for kind in (1, 2):
            for controls in variants:
                levels.append(verify_case(Effects(image, sse=False), scalar, binary32, kind, controls))
    rms, peak = map(max, zip(*levels))
    print(f"{len(levels)} cases matched Yamaha software samples and state over {FRAMES * BLOCKS:,} frames per case.")
    print(f"Maximum binary32 difference {20 * math.log10(rms):.2f} dBFS RMS and "
          f"{20 * math.log10(peak):.2f} dBFS peak.")


if __name__ == "__main__":
    main()

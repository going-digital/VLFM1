#!/usr/bin/env python3
"""Compare the C insert kernel with the reverse project's effect_kernel_probe."""

import argparse
import ctypes
import math
import os
from pathlib import Path
import random
from struct import pack, unpack_from
import subprocess
import tempfile

from check_reverb_layout import bank_records


PROJECT = Path(__file__).resolve().parent.parent
FRAMES = 32768
FIRST = 0x6D
COUNT = 0xB3 - FIRST + 1
EFFECT_SETTINGS_BYTES = 104
COEFFICIENT_BYTES = 768 * 4
WORD_BYTES = 192 * 4
CONFIG_BYTES = COEFFICIENT_BYTES + WORD_BYTES
FLOAT_POINTER = ctypes.POINTER(ctypes.c_float)


class History(ctypes.Structure):
    _fields_ = [("samples", ctypes.c_float * 9)]


def insert_library(directory, reference=False):
    library = directory / ("reference.so" if reference else "candidate.so")
    command = [os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off", "-fPIC", "-shared",
               str(PROJECT / "firmware" / "insert.c"), "-o", str(library)]
    if reference:
        command.insert(1, "-DFMPM_INSERT_REFERENCE")
    subprocess.run(command, check=True)
    return ctypes.CDLL(str(library))


def kernel(directory, reference):
    process = insert_library(directory, reference).fmpm_insert_process
    process.argtypes = [ctypes.POINTER(History), FLOAT_POINTER, ctypes.c_bool, ctypes.c_uint, FLOAT_POINTER]
    process.restype = None
    return process


def configurations(records):
    distortion_start = EFFECT_SETTINGS_BYTES + 2 * CONFIG_BYTES
    for index, record in enumerate(records):
        distortion_kind = record[-4]
        if distortion_kind:
            coefficients = record[distortion_start:distortion_start + COEFFICIENT_BYTES]
            yield index, "distortion", distortion_kind != 8, coefficients + bytes(WORD_BYTES)
        if record[41] == 75:
            yield index, "amp simulator", True, record[EFFECT_SETTINGS_BYTES:EFFECT_SETTINGS_BYTES + CONFIG_BYTES]


def render(process, values, nonlinear, stimulus):
    state = History()
    stereo = (ctypes.c_float * (2 * FRAMES)).from_buffer_copy(stimulus)
    # Exercise a split that does not align to the software reference block.
    split = 503
    process(ctypes.byref(state), values, nonlinear, split, stereo)
    remainder = ctypes.cast(ctypes.byref(stereo, split * 8), FLOAT_POINTER)
    process(ctypes.byref(state), values, nonlinear, FRAMES - split, remainder)
    return bytes(stereo), bytes(state)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("demo_bank", type=Path, help="Captured demo_configurations.bin")
    parser.add_argument("oracle", type=Path, help="Built effect_kernel_probe from the reverse engineering project")
    args = parser.parse_args()
    records = bank_records(args.demo_bank, b"MEGDEMO1")
    cases = list(configurations(records))
    if not cases:
        parser.error("No supported insert captures in the bank")
    rng = random.Random(0x51F0)
    values = [float(rng.randrange(-32768, 32768)) for _ in range(FRAMES)]
    stimulus = pack(f"<{2 * FRAMES}f", *values, *[0.0] * FRAMES)

    with tempfile.TemporaryDirectory(prefix="fmpm-insert-") as folder:
        root = Path(folder)
        ref = kernel(root, True)
        single = kernel(root, False)
        input_file, config, output = (root / name for name in ("input.f32", "config.bin", "output.bin"))
        input_file.write_bytes(stimulus)
        for index, name, nonlinear, data in cases:
            config.write_bytes(data)
            subprocess.run([args.oracle.resolve(), "1" if nonlinear else "2", config, input_file, output],
                           check=True)
            expected = output.read_bytes()
            lanes = (ctypes.c_float * COUNT)(*(unpack_from("<f", data, slot * 16)[0]
                                               for slot in range(FIRST, FIRST + COUNT)))
            audio, history = render(ref, lanes, nonlinear, stimulus)
            if audio + history != expected[:8 * FRAMES + 36]:
                parser.error(f"Binary64 audio or filter state differs for demo setup {index} {name}")
            actual, _ = render(single, lanes, nonlinear, stimulus)
            samples = unpack_from(f"<{2 * FRAMES}f", actual)
            if not all(math.isfinite(value) for value in samples):
                parser.error(f"Non-finite single-precision audio for demo setup {index} {name}")
            difference = max(abs(a - b) for a, b in zip(samples, unpack_from(f"<{2 * FRAMES}f", audio)))
            print(f"Demo setup {index} {name}: bit-identical binary64 audio and state, "
                  f"single-precision peak error {difference:.6g} PCM")


if __name__ == "__main__":
    main()

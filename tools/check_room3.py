#!/usr/bin/env python3
"""Compare the compact Room 3 C kernel with the archived Yamaha renderer."""

import argparse
import ctypes
import math
from pathlib import Path
import random
from struct import pack, unpack
import subprocess
import tempfile

from check_reverb_layout import patch_settings
from fm1_modulation_assets import load_software_engine
from fm1_room3_assets import ENTRY, PROGRAM, configure_room3

ROOT = Path(__file__).resolve().parents[1]
F32 = ctypes.c_float
U16 = ctypes.c_uint16


class Config(ctypes.Structure):
    _fields_ = [("lengths", U16 * 9), ("ages", U16 * 9), ("early_age", U16),
                ("late_ages", (U16 * 4) * 2), ("input_filter", (F32 * 3) * 2),
                ("input_feedback", F32), ("diffusion", (F32 * 4) * 4), ("feedback", (F32 * 3) * 4),
                ("early_gain", F32), ("late_gain", F32)]


def archive(oracle, signal):
    pcm = bytearray()
    for start in range(0, len(signal), 256):
        block = signal[start:start + 256]
        oracle.u.mem_write(oracle.buses, pack("<1280f", *([0.0]*768 + block[::2] + block[1::2] + [0.0]*256)))
        oracle.call(ENTRY)
        sides = [unpack("<128f", oracle.u.mem_read(oracle.buses + offset, 512)) for offset in (3072, 3584)]
        pcm.extend(pack("<256f", *(sample for pair in zip(*sides) for sample in pair)))
    return bytes(pcm)


def load_kernel(directory, single):
    wrapper = directory / "state_size.c"
    wrapper.write_text('#include "room3.h"\nunsigned state_size(void) { return sizeof(struct fmpm_room3); }\n')
    binary = directory / ("room32.so" if single else "room64.so")
    flags = ["-DFMPM_ROOM3_FLOAT"] if single else []
    subprocess.run(["cc", "-std=c11", "-O2", "-ffp-contract=off", "-shared", "-fPIC",
                    "-Wall", "-Wextra", "-Werror", *flags, "-I", ROOT / "firmware",
                    wrapper, ROOT / "firmware/room3.c", "-o", binary], check=True)
    lib = ctypes.CDLL(str(binary))
    lib.state_size.restype = ctypes.c_uint
    lib.fmpm_room3_reset.argtypes = [ctypes.c_void_p, ctypes.POINTER(Config), ctypes.POINTER(F32), ctypes.c_uint]
    lib.fmpm_room3_reset.restype = ctypes.c_bool
    lib.fmpm_room3_process.argtypes = [ctypes.c_void_p, ctypes.POINTER(Config), ctypes.c_uint, ctypes.c_void_p]
    lib.fmpm_room3_process.restype = None
    return lib


def trial(lib, config, signal, block):
    state = ctypes.create_string_buffer(lib.state_size())
    count = sum(config.lengths)
    history = (F32 * count)(*([float("nan")] * count))
    if lib.fmpm_room3_reset(state, ctypes.byref(config), history, count - 1):
        raise ValueError("Room 3 accepted an undersized history")
    if not lib.fmpm_room3_reset(state, ctypes.byref(config), history, count):
        raise ValueError("Room 3 rejected the compiled history")
    pcm = (F32 * len(signal))(*signal)
    for start in range(0, len(signal) // 2, block):
        lib.fmpm_room3_process(state, ctypes.byref(config), min(block, len(signal) // 2 - start),
                               ctypes.byref(pcm, 8 * start))
    return bytes(pcm)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path)
    parser.add_argument("engine", type=Path)
    args = parser.parse_args()
    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    _, effects = list(patch_settings(rom))[PROGRAM]
    Effects, image = load_software_engine(args.research, args.engine)
    oracle = Effects(image, sse=False)
    config = Config()
    for field, data in configure_room3(oracle, effects).items():
        if field in ("lengths", "ages"):
            getattr(config, field)[:] = data
        elif field in ("late_ages", "input_filter", "diffusion", "feedback"):
            for row, source in zip(getattr(config, field), data):
                row[:] = source
        else:
            setattr(config, field, data)

    rng = random.Random(ENTRY)
    signal = [4096.0, 0.0] + [0.0] * (2 * 4096 - 2)
    signal.extend(rng.randrange(-4096, 4096) for _ in range(2 * 32768))
    signal.extend([0.0] * (2 * 28672))
    expected = archive(oracle, signal)
    with tempfile.TemporaryDirectory(prefix="fmpm-room3-") as folder:
        exact, binary32 = [load_kernel(Path(folder), single) for single in (False, True)]
        if trial(exact, config, signal, 127) != expected:
            raise ValueError("Room 3 reference precision differs from the archived software")
        result = trial(binary32, config, signal, 61)
        if result != trial(binary32, config, signal, 128):
            raise ValueError("Room 3 output depends on block size")
        pcm = f"<{len(signal)}f"
        errors = [abs(a - b) for a, b in zip(unpack(pcm, result), unpack(pcm, expected))]
        if not all(map(math.isfinite, errors)) or max(errors) >= 0.02:
            raise ValueError("Room 3 binary32 error exceeds 0.02 PCM units")
    print(f"Exact reference over {len(signal)//2:,} stereo frames, {sum(config.lengths):,} history samples, "
          f"binary32 peak error {max(errors):.7f} PCM, block independent.")


if __name__ == "__main__":
    main()

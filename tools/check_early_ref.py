#!/usr/bin/env python3
"""Compare the compact C reflection kernel with the archived Yamaha engine."""

import argparse
import ctypes
import math
import os
from pathlib import Path
import random
from struct import pack, unpack
import subprocess
from tempfile import TemporaryDirectory

from check_reverb_layout import patch_settings
from fm1_custom_effect_assets import DemoEffects
from fm1_early_ref_assets import SOFTWARE_TYPES, configure
from fm1_modulation_assets import load_software_engine

ROOT = Path(__file__).resolve().parent.parent
STEREO = ctypes.c_float * 2
FRAMES = 128


class Config(ctypes.Structure):
    _fields_ = [("lengths", ctypes.c_uint16 * 7), ("ages", (ctypes.c_uint16 * 7) * 2),
                ("input_filter", (ctypes.c_float * 3) * 2), ("diffusion", (ctypes.c_float * 4) * 4),
                ("pickups", (ctypes.c_float * 7) * 2), ("pickup_feedback", ctypes.c_float * 4)]


def load_kernel(directory, single_precision):
    wrapper = directory / "state_size.c"
    wrapper.write_text('#include "early_ref.h"\nunsigned state_size(void) { return sizeof(struct fmpm_early_ref); }\n')
    output = directory / ("value32.so" if single_precision else "value64.so")
    flags = ["-DFMPM_EARLY_FLOAT"] if single_precision else []
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off", "-shared", "-fPIC",
                    *flags, "-I", ROOT / "firmware", wrapper, ROOT / "firmware/early_ref.c", "-o", output],
                   check=True)
    kernel = ctypes.CDLL(str(output))
    pointer = ctypes.POINTER(ctypes.c_float)
    kernel.state_size.restype = ctypes.c_uint
    kernel.fmpm_early_ref_reset.argtypes = [ctypes.c_void_p, ctypes.POINTER(Config), pointer, pointer,
                                           pointer, ctypes.c_uint]
    kernel.fmpm_early_ref_reset.restype = ctypes.c_int
    kernel.fmpm_early_ref_process.argtypes = [ctypes.c_void_p, ctypes.c_uint, pointer]
    kernel.fmpm_early_ref_process.restype = None
    return kernel


def trial(kernel, data, stimulus, block):
    config = Config()
    for field, values in data.items():
        target = getattr(config, field)
        if field in ("lengths", "pickup_feedback"):
            target[:] = values
        else:
            for row, source in zip(target, values):
                row[:] = source
    state = ctypes.create_string_buffer(kernel.state_size())
    capacity = sum(config.lengths)
    history = (ctypes.c_float * capacity)(*([float("nan")] * capacity))
    for size, expected in ((capacity - 1, -1), (capacity, 0)):
        if kernel.fmpm_early_ref_reset(state, ctypes.byref(config), STEREO(0, 0), STEREO(1, 1), history, size) != expected:
            raise ValueError("Unexpected reflection kernel reset result")
    length = len(stimulus) // 2
    audio = (ctypes.c_float * len(stimulus))(*stimulus)
    for start in range(0, length, block):
        pointer = ctypes.cast(ctypes.byref(audio, start * 8), ctypes.POINTER(ctypes.c_float))
        kernel.fmpm_early_ref_process(state, min(block, length - start), pointer)
    return bytes(audio)


def archived_audio(oracle, stimulus):
    expected = bytearray()
    for start in range(0, len(stimulus), FRAMES * 2):
        block = stimulus[start:start + FRAMES * 2]
        buses = [0.0] * 768 + block[::2] + block[1::2] + [0.0] * 256
        oracle.u.mem_write(oracle.buses, pack("<1280f", *buses))
        oracle.call(0x216F0)
        left = unpack("<128f", oracle.u.mem_read(oracle.buses + 3072, 512))
        right = unpack("<128f", oracle.u.mem_read(oracle.buses + 3584, 512))
        expected.extend(pack("<256f", *(sample for frame in zip(left, right) for sample in frame)))
    return bytes(expected)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path)
    parser.add_argument("engine", type=Path)
    args = parser.parse_args()
    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    settings = list(patch_settings(rom)) + DemoEffects.read(args.research, rom).settings
    Effects, image = load_software_engine(args.research, args.engine)
    rng = random.Random(0x216F0)
    stimulus = [rng.randrange(-4096, 4096) for _ in range(32768)] + [0.0] * 32768
    pcm = f"<{len(stimulus)}f"
    with TemporaryDirectory(prefix="fmpm-early-ref-") as folder:
        exact, binary32 = [load_kernel(Path(folder), single) for single in (False, True)]
        for index, (_, effects) in enumerate(settings):
            if effects[41:43] not in SOFTWARE_TYPES:
                continue
            oracle = Effects(image, sse=False)
            oracle.controller()
            config = configure(oracle, effects)
            reference = archived_audio(oracle, stimulus)
            if trial(exact, config, stimulus, 127) != reference:
                raise ValueError(f"Profile {index}: compact C differs from the archived engine")
            actual = trial(binary32, config, stimulus, 61)
            if actual != trial(binary32, config, stimulus, 128):
                raise ValueError(f"Profile {index}: output changes with block size")
            differences = [a - b for a, b in zip(unpack(pcm, actual), unpack(pcm, reference))]
            if not all(map(math.isfinite, differences)) or max(map(abs, differences)) > 0.02:
                raise ValueError(f"Profile {index}: unexpected binary32 output error")
            print(f"Profile {index}: exact match over {len(stimulus) // 2:,} stereo frames, "
                  f"{sum(config['lengths']):,} history samples, binary32 peak error {max(map(abs, differences)):.7f}.")


if __name__ == "__main__":
    main()

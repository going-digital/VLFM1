#!/usr/bin/env python3
"""Verify Rotary Speaker against the archived kernel and the factory replay."""

import argparse
import ctypes
import math
import os
from pathlib import Path
import random
from struct import pack, unpack
import subprocess
from tempfile import TemporaryDirectory

from check_fm1_delay import phrase, sample_span, stereo_difference
from check_fm1_drive import compare_bank
from check_fm1_reverb import record
from check_reverb_layout import patch_settings
from fm1_modulation_assets import load_software_engine
from fm1_rotary_assets import ENTRY, HISTORY, ROTARY, software_rotary


ROOT = Path(__file__).resolve().parent.parent
FLOAT = ctypes.c_float
BAND = FLOAT * 3
SHELVES = BAND * 2
MID = FLOAT * 5


class Config(ctypes.Structure):
    _fields_ = [("increment", ctypes.c_uint32), ("excursion", FLOAT), ("shelves", SHELVES), ("mid", MID)]


def load_kernel(directory):
    wrapper = directory / "rotary-size.c"
    wrapper.write_text('#include "rotary.h"\nunsigned state_size(void) { return sizeof(struct fmpm_rotary); }\n')
    library = directory / "rotary.so"
    firmware = ROOT / "firmware"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off", "-shared", "-fPIC",
                    "-I", firmware, wrapper, firmware / "rotary.c", "-o", library], check=True)
    kernel = ctypes.CDLL(str(library))
    pointer = ctypes.POINTER(FLOAT)
    kernel.state_size.restype = ctypes.c_uint
    kernel.fmpm_rotary_reset.argtypes = [ctypes.c_void_p, pointer]
    kernel.fmpm_rotary_reset.restype = None
    kernel.fmpm_rotary_process.argtypes = [ctypes.c_void_p, ctypes.POINTER(Config), ctypes.c_uint, pointer, pointer]
    kernel.fmpm_rotary_process.restype = None
    return kernel


def render(kernel, config, values, block):
    count = len(values)
    state = ctypes.create_string_buffer(kernel.state_size())
    history = (FLOAT * HISTORY)(*([float("nan")] * HISTORY))
    mono, stereo = (FLOAT * count)(*values), (FLOAT * (2 * count))()
    kernel.fmpm_rotary_reset(state, history)
    for start in range(0, count, block):
        source = ctypes.cast(ctypes.byref(mono, start * 4), ctypes.POINTER(FLOAT))
        output = ctypes.cast(ctypes.byref(stereo, start * 8), ctypes.POINTER(FLOAT))
        kernel.fmpm_rotary_process(state, ctypes.byref(config), min(block, count - start), source, output)
    return stereo


def check_oracle(research, engine, settings, directory):
    Effects, image = load_software_engine(research, engine)
    kernel = load_kernel(directory)
    rng = random.Random(12212)
    frames = [0.45] + [0] * 255 + [rng.uniform(-0.15, 0.15) for _ in range(65536 - 256)]
    for index, effects in settings.items():
        oracle = Effects(image, sse=False)
        increment, excursion, shelves = software_rotary(oracle, effects)
        config = Config(increment, excursion, SHELVES(*(BAND(*band) for band in shelves)), MID(1, 0, 0, 0, 0))
        result = render(kernel, config, frames, 61)
        if bytes(result) != bytes(render(kernel, config, frames, 256)) or not all(map(math.isfinite, result)):
            raise ValueError("Rotary Speaker output changed with callback size")
        error = 0.0
        buses = oracle.read32(oracle.state + 8)
        for start in range(0, len(frames), 128):
            source = pack("<128f", *frames[start:start + 128])
            for offset in (0xC00, 0xE00):
                oracle.u.mem_write(buses + offset, source)
            oracle.call(ENTRY)
            for side, offset in enumerate((0xC00, 0xE00)):
                expected = unpack("<128f", oracle.u.mem_read(buses + offset, 512))
                error = max(error, max(abs(a - b) for a, b in zip(expected, result[2*start+side:2*(start+128):2])))
        if error > 0.0002:
            raise ValueError(f"Rotary Speaker factory index {index} differs from the Yamaha kernel by {error:.8g}")
        print(f"Factory index {index}: C compact ring matched the archived Rotary kernel within {error:.8g}.")


def check_routes(candidate, directory, indices):
    def play(index, send=0, pan=64, ending="wait 400"):
        controls = f"midi TRS B0 5B {send:02X}\nmidi TRS B0 5D {send:02X}\nmidi TRS B0 0A {pan:02X}\nwait 20\n"
        script = phrase(index + 1, send, ending).replace("wav wind.wav", controls + "wav wind.wav")
        return record(candidate, directory, "rotary", script)

    for index in indices:
        isolated = play(index)
        active = sample_span(isolated, 75, 215)
        peak = max(abs(sample) for frame in active for sample in frame)
        if peak <= 5 or (stereo_difference(active) <= 4) != (index == 115):
            raise ValueError(f"Factory index {index} did not produce its expected stereo or stationary insert")
        if isolated != play(index, send=127):
            raise ValueError(f"Factory index {index}'s insert changed with part sends")
        if any(left or right for left, right in sample_span(play(index, ending="midi TRS B0 78 00\nwait 400"), 250, 600)):
            raise ValueError(f"Factory index {index} produced audio after All Sound Off")
    if stereo_difference(sample_span(play(115, pan=1), 75, 215)) <= 4:
        raise ValueError("Xynth's mixed dry path did not follow part pan")
    print("Verified rotating SimpleBa and SlitMinu, stationary Xynth with a panned dry path, and All Sound Off.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("research", type=Path)
    parser.add_argument("--oracle", type=Path, help="Also verify the C kernel directly against the Yamaha engine")
    args = parser.parse_args()
    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    settings = {index: effects for index, (_, effects) in enumerate(patch_settings(rom))
                if effects[41:43] == bytes((ROTARY, 0)) and effects[67:69] == b"\0\0"}
    if len(settings) != 3:
        raise ValueError("Expected three factory Rotary Speaker inserts")
    with TemporaryDirectory(prefix="fmpm-rotary-") as name:
        directory = Path(name)
        if args.oracle:
            check_oracle(args.research, args.oracle, settings, directory)
        reference, candidate = args.reference.resolve(), args.candidate.resolve()
        check_routes(candidate, directory, settings)
        compare_bank(reference, candidate, directory, {divmod(index, 128) for index in settings})


if __name__ == "__main__":
    main()

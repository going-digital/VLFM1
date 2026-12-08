#!/usr/bin/env python3
"""Compare generated factory Echo and Cross Delay with the original S-YXG50 DSP."""

import argparse
from array import array
import ctypes
import json
import math
from pathlib import Path
import random
import re
from struct import pack
from tempfile import TemporaryDirectory

from capture_factory_delay import CROSS_DELAY, ECHO, patch_settings
from check_delay_lr import FloatPointer, stereo_kernel
from fm1_custom_effect_assets import DemoEffects
from fm1_stereo_delay_assets import compact_config, configure, history_samples, load_software_engine
from pack_factory import factory_records


BLOCK = 128
FRAMES = 132_096
ORACLE_DELAY_SSE = 0x244B0


def asset_array(text, name):
    match = re.search(rf"\b{name}\[[^\]]*\](?:\[\d+\])*\s*=\s*\{{(.*?)\}};", text, re.S)
    if not match:
        raise ValueError(f"Missing {name} in the generated delay assets")
    return match[1]


def load_assets(path):
    text = path.read_text()
    indices = {int(program): int(value) for program, value in
               re.findall(r"\[(\d+)\]\s*=\s*(\d+)", asset_array(text, "factory_delay_index"))}
    patches = re.findall(r"^    \{\n(.*?)^    \},", asset_array(text, "factory_delay_patches"), re.S | re.M)
    offsets = []
    for patch in patches:
        slot = re.search(r"\.stereo\s*=\s*(\d+)", patch)
        offsets.append(int(slot[1]) if slot else 0)
    configs = []
    for line in asset_array(text, "factory_stereo_delay_configs").splitlines():
        if not line.strip():
            continue
        if not re.fullmatch(r"\s*\{\{[\d, ]+\}, \{[-\d, ]+\}, -?\d+, -?\d+, (?:true|false)\},", line):
            raise ValueError(f"Unrecognized generated stereo delay row {line}")
        nums = [int(value) for value in re.findall(r"-?\d+", line)]
        configs.append((tuple(nums[:4]), tuple(nums[4:6]), nums[6], nums[7], "true" in line))
    filters = [float.fromhex(token[:-1]) for token in re.findall(
        r"-?0x[\da-f.]+p[+-]\d+f", asset_array(text, "factory_stereo_delay_filter"))]
    if len(filters) != 6:
        raise ValueError("Expected two three-coefficient stereo delay filter sections")
    return indices, offsets, configs, (tuple(filters[:3]), tuple(filters[3:]))


def input_audio():
    signal = array("f", [0.0]) * (FRAMES * 2)
    signal[0], signal[39] = 16_384.0, -8_192.0
    noise = random.Random(0x244B0)
    for i in range(8192 * 2, 55_000 * 2):
        signal[i] = noise.randrange(-4096, 4096)
    return signal


def yamaha_delay(oracle, signal):
    if oracle.read32(oracle.state + 0x188) != 0x10000000 + ORACLE_DELAY_SSE:
        raise ValueError("Expected the archived stereo delay stage")
    result = array("f")
    quiet = bytes(3 * BLOCK * 8)
    for i in range(0, len(signal), 2 * BLOCK):
        block = signal[i:i + 2 * BLOCK]
        oracle.u.mem_write(oracle.buses, quiet + block[::2].tobytes() + block[1::2].tobytes())
        oracle.call(ORACLE_DELAY_SSE)
        output = array("f", [0.0]) * (2 * BLOCK)
        output[::2] = array("f", oracle.u.mem_read(oracle.buses + 6 * BLOCK * 4, BLOCK * 4))
        output[1::2] = array("f", oracle.u.mem_read(oracle.buses + 7 * BLOCK * 4, BLOCK * 4))
        result.extend(output)
    return result


def c_delay(kernel, config, signal, block):
    state = ctypes.create_string_buffer(kernel.stereo_size())
    history = (ctypes.c_float * history_samples(config))()
    if kernel.fmpm_delay_stereo_reset(state, ctypes.byref(config), history, len(history)):
        raise ValueError("FM-1 delay rejected its recovered history size")
    pcm = (ctypes.c_float * len(signal)).from_buffer_copy(signal)
    for i in range(0, len(signal) // 2, block):
        start = ctypes.cast(ctypes.byref(pcm, i * 8), FloatPointer)
        kernel.fmpm_delay_stereo_process(state, min(block, len(signal) // 2 - i), start)
    return array("f", bytes(pcm))


def compare(args):
    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    names = [r[:8].decode("ascii").rstrip(" \0") for r in factory_records(rom)]
    settings = list(patch_settings(rom))
    indices, patches, packed, filters = load_assets(args.delay_assets)
    candidates = [(names[i], i, effects, patches[indices[i] - 1] if i in indices else 0)
                  for i, (_, effects) in enumerate(settings) if effects[41] in (ECHO, CROSS_DELAY)]
    if {e[41] for _, _, e, _ in candidates} != {ECHO, CROSS_DELAY}:
        raise ValueError("Expected factory presets for both stereo delay algorithms")
    if args.demos:
        demos = DemoEffects.read(args.research, rom)
        folders = sorted((args.research / "analysis/emulation/all_demos").glob("[0-9][0-9]_*"))
        candidates.extend((folder.name, None, effects, None) for folder, (_, effects) in zip(folders, demos.settings)
                          if effects[41] in (ECHO, CROSS_DELAY))
    signal = input_audio()
    Effects, image = load_software_engine(args.research, args.engine)
    with TemporaryDirectory(prefix="fmpm-syxg-delay-") as folder:
        kernel = stereo_kernel(Path(folder))
        for name, program, effects, slot in candidates:
            kind = effects[41]
            oracle = Effects(image, sse=True)
            oracle.controller()
            config = configure(oracle, effects)
            actual_filters, actual_packed = compact_config(config, kind == ECHO)
            matching = actual_packed in packed if slot is None else slot > 0 and actual_packed == packed[slot - 1]
            if actual_filters != filters or not matching:
                raise ValueError(f"{name} has a different generated delay configuration")
            expected = yamaha_delay(oracle, signal)
            actual = c_delay(kernel, config, signal, 64)
            if actual.tobytes() != c_delay(kernel, config, signal, 127).tobytes():
                raise ValueError(f"{name} changes with callback size")
            if not all(map(math.isfinite, expected)) or not all(map(math.isfinite, actual)) or not any(expected):
                raise ValueError(f"{name} has an invalid response")
            peak_error = max(abs(a - b) for a, b in zip(actual, expected))
            result = dict(name=name, effect="Echo" if kind == ECHO else "Cross Delay", frames=FRAMES,
                          first_wet_frame=[next((i for i, x in enumerate(expected[ch::2]) if abs(x) > .01), None)
                                           for ch in range(2)],
                          byte_identical=actual.tobytes() == expected.tobytes(), peak_error_pcm=peak_error)
            if program is not None:
                result.update(bank=program // 128 + 1, program=program % 128 + 1)
            yield result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path)
    parser.add_argument("engine", type=Path)
    parser.add_argument("delay_assets", type=Path)
    parser.add_argument("--demos", action="store_true", help="Also check the onboard stereo-delay configurations")
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    results = []
    for result in compare(args):
        print(json.dumps(result), flush=True)
        results.append(result)
    if args.output:
        args.output.write_text(json.dumps(results, indent=2) + "\n")
    if any(result["peak_error_pcm"] > .02 for result in results):
        raise SystemExit("S-YXG50 comparison exceeded 0.02 PCM units at 32768 full scale")


if __name__ == "__main__":
    main()

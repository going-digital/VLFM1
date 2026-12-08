#!/usr/bin/env python3
"""Render the captured reverb banks through the C kernel with two precisions."""

import argparse
import ctypes
import math
import os
from pathlib import Path
import subprocess
import tempfile

import numpy as np

from check_reverb_layout import bank_records, packed_history_samples, smallest_equivalent_ring


PROJECT = Path(__file__).resolve().parent.parent
FRAMES = 132_096
RING = 32_768
FLOAT_POINTER = ctypes.POINTER(ctypes.c_float)


def compile_kernel(directory, reference, wide_ring=False, packed=False, shared=False):
    name = "reference" if reference else "candidate"
    if wide_ring:
        name += "-wide"
    if packed:
        name += "-packed"
    if shared:
        name += "-shared"
    library = directory / f"{name}.so"
    wrapper = directory / "size.c"
    wrapper.write_text('#include "reverb.h"\nunsigned reverb_size(void) { return sizeof(struct fmpm_reverb); }\n')
    command = [os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off", "-fPIC", "-shared",
               "-I", str(PROJECT / "firmware"), str(wrapper), str(PROJECT / "firmware" / "reverb.c"),
               "-o", str(library)]
    if reference:
        command.insert(1, "-DFMPM_REVERB_REFERENCE")
    if wide_ring:
        command.insert(1, "-DFMPM_REVERB_WIDE_RING")
    if packed:
        command.insert(1, "-DFMPM_REVERB_PACKED")
    if shared:
        command.insert(1, "-DFMPM_SHARED_EFFECT_HISTORY")
    subprocess.run(command, check=True)
    kernel = ctypes.CDLL(str(library))
    gain_type = ctypes.c_double if reference else ctypes.c_float
    kernel.reverb_size.restype = ctypes.c_uint
    reset_args = [ctypes.c_void_p, ctypes.c_char_p, ctypes.POINTER(gain_type)]
    if shared:
        kernel.fmpm_reverb_reset_shared.argtypes = [*reset_args, FLOAT_POINTER, ctypes.c_uint]
        kernel.fmpm_reverb_reset_shared.restype = ctypes.c_int
    else:
        kernel.fmpm_reverb_reset.argtypes = reset_args
        kernel.fmpm_reverb_reset.restype = ctypes.c_int
    kernel.fmpm_reverb_process.argtypes = [ctypes.c_void_p, ctypes.c_uint, FLOAT_POINTER, FLOAT_POINTER]
    kernel.fmpm_reverb_process.restype = None
    return kernel, gain_type


def gesture():
    samples = np.zeros(FRAMES, dtype=np.float32)
    samples[0] = 512
    random = 0xabcdef12
    for frame in range(280 * 128):
        random = (random * 1664525 + 1013904223) & 0xffffffff
        if frame >= 128:
            samples[frame] = (random >> 24) - 128
    return samples


def render(implementation, record, samples, shared=False):
    kernel, gain_type = implementation
    # malloc-backed NumPy storage is aligned for both versions of the state.
    # A patch reset must mask old delay contents, even for a reused buffer.
    state = np.full(kernel.reverb_size(), 0xFF, dtype=np.uint8)
    gain = (gain_type * 2)(*(0 if code == 255 else math.sqrt(0.5) * 2 ** ((24 - code) / 16)
                            for code in record[292:294]))
    if shared:
        capacity = packed_history_samples(record)
        arena = np.full(RING + 1, 0xFFFFFFFF, dtype=np.uint32)
        pointer = arena.ctypes.data_as(FLOAT_POINTER)
        reset = kernel.fmpm_reverb_reset_shared
        if reset(state.ctypes.data, record, gain, pointer, capacity - 1) >= 0:
            raise ValueError("Shared reverb accepted an undersized history")
        if reset(state.ctypes.data, record, gain, pointer, capacity) != capacity:
            raise ValueError("Shared reverb disagrees with the calculated history size")
    elif kernel.fmpm_reverb_reset(state.ctypes.data, record, gain):
        raise ValueError("Reverb rejected a captured bank")
    stereo = np.empty((samples.size, 2), dtype=np.float32)
    kernel.fmpm_reverb_process(state.ctypes.data, samples.size, samples.ctypes.data_as(FLOAT_POINTER),
                               stereo.ctypes.data_as(FLOAT_POINTER))
    if shared and np.any(arena[capacity:] != 0xFFFFFFFF):
        raise ValueError("Shared reverb wrote beyond its history")
    if not np.isfinite(stereo).all():
        raise ValueError("Non-finite reverb output")
    return stereo


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("bank", type=Path, help="Captured native_reverb.bin from the reverse engineering checkout")
    parser.add_argument("--reference-pcm", type=Path, help="Write interleaved binary64-engine reference samples as float32")
    parser.add_argument("--packed", action="store_true", help="Verify the packed delay histories in both precisions")
    args = parser.parse_args()
    records = bank_records(args.bank, b"DENSITY2")
    inputs = gesture()

    with tempfile.TemporaryDirectory(prefix="fmpm-reverb-") as folder:
        reference = compile_kernel(Path(folder), True, wide_ring=True)
        compact = compile_kernel(Path(folder), True)
        candidate = compile_kernel(Path(folder), False)
        if args.packed:
            packed_reference = compile_kernel(Path(folder), True, packed=True)
            packed_candidate = compile_kernel(Path(folder), False, packed=True)
            shared_candidate = compile_kernel(Path(folder), False, packed=True, shared=True)
        peak_error = 0.0
        residual = 0.0
        with args.reference_pcm.open("wb") if args.reference_pcm else open(os.devnull, "wb") as capture:
            for index, record in enumerate(records):
                if smallest_equivalent_ring(record) > RING:
                    parser.error(f"Bank {index} exceeds the C kernel's delay ring")
                expected = render(reference, record, inputs)
                reduced = render(compact, record, inputs)
                if not np.array_equal(expected.view(np.uint32), reduced.view(np.uint32)):
                    parser.error(f"Bank {index} changed audio with the compact delay ring")
                actual = render(candidate, record, inputs)
                if args.packed:
                    for baseline, packed in ((expected, packed_reference), (actual, packed_candidate)):
                        rendered = render(packed, record, inputs)
                        if not np.array_equal(baseline.view(np.uint32), rendered.view(np.uint32)):
                            parser.error(f"Bank {index} changed audio with packed delay histories")
                    shared = render(shared_candidate, record, inputs, shared=True)
                    if not np.array_equal(actual.view(np.uint32), shared.view(np.uint32)):
                        parser.error(f"Bank {index} changed audio with shared delay histories")
                capture.write(expected.astype("<f4", copy=False).tobytes())
                difference = actual.astype("f8") - expected
                peak_error = max(peak_error, np.max(np.abs(difference)))
                residual = max(residual, np.sqrt(np.mean(difference * difference)))
        print(f"{len(records)} banks × {FRAMES:,} frames, single-precision state {candidate[0].reverb_size():,} bytes")
        print("Compact binary64 output matches the full delay ring byte for byte.")
        if args.packed:
            print(f"Packed delay histories match both precisions byte for byte and use "
                  f"{packed_candidate[0].reverb_size():,} bytes in single precision.")
            print("The shared histories produce the same output and fit within the calculated sizes.")
        print(f"Worst peak error {peak_error:.7g}; worst RMS error {residual:.7g} "
              f"({20 * math.log10(max(residual, 1e-30) / 32768):.1f} dBFS)")


if __name__ == "__main__":
    main()

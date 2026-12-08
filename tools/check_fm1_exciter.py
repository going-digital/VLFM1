#!/usr/bin/env python3
"""Test the Aural Exciter kernel, mixer and factory bank isolation."""

import argparse
import ctypes
import math
import os
from pathlib import Path
import subprocess
import tempfile

from check_fm1_delay import phrase, sample_span, stereo_difference
from check_fm1_drive import compare_bank
from check_fm1_reverb import record
from check_reverb_layout import patch_settings
from fm1_exciter_assets import load_exciter


ROOT = Path(__file__).resolve().parent.parent
FLOAT = ctypes.c_float


class ExciterConfig(ctypes.Structure):
    _fields_ = [("input_gain", FLOAT), ("input_feedback", FLOAT * 2),
                ("output_feedback", FLOAT), ("drive", FLOAT), ("mix", FLOAT)]


class ExciterState(ctypes.Structure):
    _fields_ = [("detector", FLOAT * 5), ("input", FLOAT * 2), ("filtered", FLOAT * 2),
                ("shaped", FLOAT), ("wet", FLOAT), ("dry", FLOAT)]


def load_kernel(directory):
    library = directory / "exciter.so"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off",
                    "-shared", "-fPIC", ROOT / "firmware/aural_exciter.c", ROOT / "firmware/meg_dynamics.c", "-o", library], check=True)
    process = ctypes.CDLL(str(library)).fmpm_exciter_process
    process.argtypes = [ctypes.POINTER(ExciterState), ctypes.POINTER(ExciterConfig),
                        ctypes.c_uint, ctypes.POINTER(FLOAT), ctypes.POINTER(FLOAT)]
    process.restype = None
    return process


def render(process, config, source, block):
    length = len(source)
    state = ExciterState()
    signal = (FLOAT * length)(*source)
    stereo = (FLOAT * (2 * length))()
    for start in range(0, length, block):
        mono = ctypes.cast(ctypes.byref(signal, start * 4), ctypes.POINTER(FLOAT))
        output = ctypes.cast(ctypes.byref(stereo, start * 8), ctypes.POINTER(FLOAT))
        process(ctypes.byref(state), ctypes.byref(config), min(block, length - start), mono, output)
    return stereo


def harmonic(signal, hz, multiple):
    window = signal[-4410:]
    terms = [math.tau * hz * multiple * frame / 44100 for frame in range(len(window))]
    return 2 * math.hypot(sum(x * math.sin(a) for x, a in zip(window, terms)),
                          sum(x * math.cos(a) for x, a in zip(window, terms))) / len(window)


def check_kernel(process, configurations):
    level = .09
    bright = [level * math.sin(math.tau * 3100 * i / 44100) for i in range(17640)]
    dark = [level * math.sin(math.tau * 700 * i / 44100) for i in range(17640)]
    # Measure the linear and quadratic terms at the same corrected MU2000 probe.
    reference = ((.4413, -45.39), (.4549, -37.085), (2.8960, -38.567),
                 (.5279, -37.752), (.2902, -35.257))
    for (input_gain, feedback, output_feedback, drive, mix), (gain, h2) in zip(configurations, reference, strict=True):
        config = ExciterConfig(input_gain, (FLOAT * 2)(*feedback), output_feedback, drive, mix)
        output = render(process, config, bright, 61)
        if bytes(output) != bytes(render(process, config, bright, 256)):
            raise ValueError("Aural Exciter output depends on callback size")
        if output[::2] != output[1::2] or not all(map(math.isfinite, output)):
            raise ValueError("Aural Exciter returned invalid mono output")
        fundamental = harmonic(output[::2], 3100, 1)
        high_harmonic = harmonic(output[::2], 3100, 2)
        low_harmonic = harmonic(render(process, config, dark, 256)[::2], 700, 2)
        actual_h2 = 20 * math.log10(high_harmonic / fundamental)
        if abs(20 * math.log10(fundamental / (level * gain))) > .12 or abs(actual_h2 - h2) > .8:
            raise ValueError(f"Aural Exciter transfer differs from the MU2000: {fundamental/level=}, {actual_h2=}")
        if low_harmonic > high_harmonic / 30:
            raise ValueError("Aural Exciter harmonic generation does not follow the high-pass setting")
        config.drive *= .5
        reduced = harmonic(render(process, config, bright, 256)[::2], 3100, 2)
        if not 0 < reduced < high_harmonic:
            raise ValueError("Reduced drive did not reduce the harmonic level")
        config.mix = 0
        dry = [0.0] + list((FLOAT * (len(bright) - 1))(*bright[:-1]))
        if render(process, config, bright, 256)[::2] != dry:
            raise ValueError("Zero mix did not preserve the delayed dry input")
        config.drive, config.mix = 0, mix
        if render(process, config, bright, 256)[::2] != dry:
            raise ValueError("Zero drive did not preserve the delayed dry input")
    print("Verified the MU2000 response, cutoff, drive, mix and block independence for all five Exciter profiles.")


def check_routes(candidate, directory, indices):
    def capture(program, send, reverb=0, chorus=0, ending="wait 350"):
        settings = f"sysex f043105702010c{reverb:02x}f7\nsysex f043105702012c{chorus:02x}f7\n"
        script = phrase(program, send, ending).replace("wav wind.wav", settings + "wait 20\nwav wind.wav")
        return record(candidate, directory, "exciter-route", script)

    for index in indices:
        isolated = capture(index + 1, 0)
        active = sample_span(isolated, 80, 210)
        if max(abs(left) for left, _ in active) <= 5 or stereo_difference(active):
            raise ValueError(f"Factory program {index + 1} did not produce a centered isolated insert")
        if isolated != capture(index + 1, 127):
            raise ValueError(f"CC94 changed the Aural Exciter insert on program {index + 1}")

    for program in (39, 108):  # YamaBass and Macro
        reverb = capture(program, 0, reverb=64)
        if stereo_difference(sample_span(reverb, 270, 350)) <= 4:
            raise ValueError(f"Program {program}'s Exciter did not reach the reverb bus")
    chorus = capture(108, 0, chorus=64)
    if stereo_difference(sample_span(chorus, 80, 210)) <= 4:
        raise ValueError("Macro's Exciter did not reach the Chorus bus")
    panic = capture(108, 0, reverb=64, chorus=64, ending="midi TRS B0 78 00\nwait 350")
    if any(left or right for left, right in sample_span(panic, 260, 350)):
        raise ValueError("All Sound Off retained Exciter or effects-bus history")
    print("Verified all five inserts with CC94 isolated, plus the Chorus and reverb routes and All Sound Off.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("research", type=Path)
    args = parser.parse_args()
    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    records, configs = load_exciter(patch_settings(rom), rom, args.research)
    with tempfile.TemporaryDirectory(prefix="fmpm-exciter-") as folder:
        directory = Path(folder)
        check_kernel(load_kernel(directory), configs)
        check_routes(args.candidate.resolve(), directory, records)
        compare_bank(args.reference.resolve(), args.candidate.resolve(), directory,
                     {divmod(index, 128) for index in records})


if __name__ == "__main__":
    main()

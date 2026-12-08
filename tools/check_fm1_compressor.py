#!/usr/bin/env python3
"""Verify the Compressor kernel, three factory inserts and Thin Gtr's system return."""

import argparse
import ctypes
import math
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from check_fm1_delay import phrase, sample_span, stereo_difference
from check_fm1_drive import compare_bank
from check_fm1_reverb import record
from check_reverb_layout import patch_settings
from fm1_compressor_assets import load_compressor


ROOT = Path(__file__).resolve().parent.parent
FLOAT = ctypes.c_float
class Dynamics(ctypes.Structure):
    _fields_ = [(field, FLOAT) for field in ("sensitivity", "threshold", "attack", "release")] + [
        ("ratio", ctypes.c_int)]


class Config(ctypes.Structure):
    _fields_ = [("dynamics", Dynamics), ("output", FLOAT)]


class State(ctypes.Structure):
    _fields_ = [("detector", FLOAT * 5), ("input", FLOAT), ("filtered", FLOAT), ("delayed", FLOAT)]



def load_kernel(directory):
    library = directory / "compressor.so"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off", "-shared", "-fPIC",
                    ROOT / "firmware/compressor.c", ROOT / "firmware/meg_dynamics.c", "-o", library], check=True)
    process = ctypes.CDLL(str(library)).fmpm_compressor_process
    process.argtypes = [ctypes.POINTER(State), ctypes.POINTER(Config), ctypes.c_uint,
                        ctypes.POINTER(FLOAT), ctypes.POINTER(FLOAT)]
    process.restype = None
    return process


def render(process, config, state, values, block):
    count = len(values)
    source, stereo = (FLOAT * count)(*values), (FLOAT * (2 * count))()
    for start in range(0, count, block):
        mono = ctypes.cast(ctypes.byref(source, start * 4), ctypes.POINTER(FLOAT))
        output = ctypes.cast(ctypes.byref(stereo, start * 8), ctypes.POINTER(FLOAT))
        process(ctypes.byref(state), ctypes.byref(config), min(block, count - start), mono, output)
    return stereo


def check_kernel(process, profiles):
    # Settled wet gains from the corrected MU2000 700 Hz sweep, in bank order.
    levels = (.004, .0625, .25, .99)
    reference = ((3.9931, 2.0859, .7237, .4053),
                 (2.3775, 2.3577, 1.6405, 1.1189),
                 (3.9931, 1.9305, .5928, .3155),
                 (3.9878, 1.8838, .9652, .6965))
    cycle = [math.sin(math.tau * i / 63) for i in range(63)]
    frames = 63 * 236
    tail = 63 * 20
    for index, ((attack, threshold, output_gain), ratio) in enumerate(profiles):
        dynamics = Dynamics(0x1c48 * 32 / 32768, threshold, attack, 0x7fc0 / 32768, ratio)
        config = Config(dynamics, output_gain)
        silence = 4410
        values = [0.] * silence
        for level in levels:
            values.extend(level * value for value in cycle * (frames // len(cycle)))
            values.extend([0.] * silence)
        signal = render(process, config, State(), values, 61)
        if bytes(signal) != bytes(render(process, config, State(), values, 256)):
            raise ValueError("Compressor output changed with callback size")
        output = signal[0::2]
        if output != signal[1::2] or any(output[:silence]) or not all(map(math.isfinite, signal)):
            raise ValueError("Compressor produced invalid mono output")
        for step, (level, target) in enumerate(zip(levels, reference[index], strict=True)):
            end = silence + step * (frames + silence) + frames
            window = output[end-tail:end]
            sine = sum(sample * cycle[i % 63] for i, sample in enumerate(window))
            cosine = sum(sample * math.cos(math.tau * i / 63) for i, sample in enumerate(window))
            gain = math.hypot(sine, cosine) * 2 / (level * tail)
            if abs(20 * math.log10(gain / target)) > 0.15:
                raise ValueError(f"Compressor profile {index + 1} at {level}: {gain=}, {target=}")
    print(f"Verified quiet gain, compression knee, strong-input gain and block independence for {len(profiles)} profiles.")


def check_routes(reference, candidate, directory, indices, *, system=False):
    def play(host, program, send, ending="wait 400", *, reverb=None, chorus=None, pan=64):
        reverb = send if reverb is None else reverb
        chorus = send if chorus is None else chorus
        controls = f"midi TRS B0 5B {reverb:02X}\nmidi TRS B0 5D {chorus:02X}\nmidi TRS B0 0A {pan:02X}\nwait 20\n"
        script = phrase(program, send, ending).replace("wav wind.wav", controls + "wav wind.wav")
        return record(host, directory, "compressor", script)

    for index in indices:
        program = index + 1
        low = play(candidate, program, 0)
        active = sample_span(low, 75, 215)
        if max(abs(left) for left, _ in active) <= 5 or stereo_difference(active):
            raise ValueError(f"Program {program} did not produce centered Compressor output")
        if low != play(candidate, program, 127):
            raise ValueError(f"Program {program}'s insert changed with part sends")
        panic = play(candidate, program, 127, "midi TRS B0 78 00\nwait 400")
        if any(left or right for left, right in sample_span(panic, 250, 600)):
            raise ValueError(f"Program {program} produced audio after All Sound Off")
    print("Verified all three inserts, including independence from the system sends and All Sound Off.")
    if not system:
        for send in (0, 64, 127):
            if play(candidate, 79, send) != play(reference, 79, send):
                raise ValueError("Thin Gtr replay changed during its system-route trace")
        return

    def thin(send, *, host=candidate, pan=1, reverb=0, chorus=0, panic=False):
        ending = "midi TRS B0 78 00\nwait 400" if panic else "wait 400"
        return play(host, 79, send, ending, reverb=reverb, chorus=chorus, pan=pan)

    for pan in (1, 64, 127):
        if thin(0, pan=pan) != thin(0, host=reference, pan=pan):
            raise ValueError("Thin Gtr's post-EQ dry path changed at CC94 zero")

    levels = [thin(send) for send in (0, 1, 64, 125, 127)]
    # Hard-left part pan isolates the return on the right channel.
    peaks = [max(abs(right) for _, right in pcm) for _, pcm in levels]
    if not peaks[0] == 0 < peaks[1] < peaks[2] < peaks[3] or levels[3] != levels[4]:
        raise ValueError(f"Thin Gtr's return levels did not follow the H8 CC94 codes: {peaks}")
    right = thin(127, pan=127)
    if [right for _, right in levels[-1][1]] != [left for left, _ in right[1]]:
        raise ValueError("Thin Gtr's isolated Compressor return followed part pan")
    for settings in ({"reverb": 127}, {"chorus": 127}):
        dry, wet = thin(0, **settings), thin(127, **settings)
        for a, b, c, d in zip(levels[0][1], levels[-1][1], dry[1], wet[1]):
            # Each wet-minus-dry pair can contribute a PCM unit of rounding error.
            if any(abs((w - x) - (y - z)) > 2 for w, x, y, z in zip(d, c, b, a)):
                raise ValueError(f"Thin Gtr's Compressor fed another effect bus: {settings}")
    if any(left or right for left, right in sample_span(thin(127, panic=True), 250, 600)):
        raise ValueError("Thin Gtr produced audio after All Sound Off")
    print(f"Verified Thin Gtr's centered return, independent sends and All Sound Off. Isolated CC94 peaks: {peaks}.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("research", type=Path)
    parser.add_argument("--system-return", action="store_true",
                        help="Verify all four Compressor assignments, including Thin Gtr")
    args = parser.parse_args()
    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    records, profiles = load_compressor(patch_settings(rom), rom, args.research, system=args.system_return)
    with TemporaryDirectory(prefix="fmpm-compressor-") as name:
        directory = Path(name)
        check_kernel(load_kernel(directory), profiles)
        reference, candidate = args.reference.resolve(), args.candidate.resolve()
        inserts = [i for i, row in records.items() if row["routing"] == "insert"]
        check_routes(reference, candidate, directory, inserts, system=args.system_return)
        changed = set(records)
        compare_bank(reference, candidate, directory, {divmod(index, 128) for index in changed})


if __name__ == "__main__":
    main()

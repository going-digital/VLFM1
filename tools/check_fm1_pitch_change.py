#!/usr/bin/env python3
"""Verify the two shift voices and Pitch Change’s FM-1 insert/system routing."""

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
from check_reverb_layout import bank_records, packed_history_samples, patch_settings
from fm1_pitch_change_assets import TAP_SPACING, load_pitch_change

ROOT = Path(__file__).resolve().parent.parent
RATE = 44100
FRAMES = 24576
STEREO = ctypes.c_float * 2


class PitchConfig(ctypes.Structure):
    _fields_ = [("initial_age", ctypes.c_uint16), ("depth", ctypes.c_uint16 * 2),
                ("phase_step", ctypes.c_uint16), ("level", ctypes.c_uint16), ("feedback", ctypes.c_int16),
                ("right_phase_offset", ctypes.c_int16),
                ("descending", ctypes.c_uint8), ("mono", ctypes.c_uint8)]


def load_kernel(directory):
    wrapper = directory / "size.c"
    wrapper.write_text(r'''
#include "pitch_change.h"
unsigned state_size(void) { return sizeof(struct fmpm_pitch_change); }
void set_phase(struct fmpm_pitch_change *state, uint32_t phase) { state->phase = phase; }
''')
    library = directory / "pitch.so"
    firmware = ROOT / "firmware"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off", "-shared", "-fPIC",
                    "-I", firmware, wrapper, firmware / "pitch_change.c", "-o", library], check=True)
    kernel = ctypes.CDLL(str(library))
    pointer = ctypes.POINTER(ctypes.c_float)
    kernel.state_size.restype = ctypes.c_uint
    kernel.set_phase.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
    kernel.fmpm_pitch_change_reset.argtypes = [ctypes.c_void_p, ctypes.POINTER(PitchConfig), pointer, ctypes.c_uint]
    kernel.fmpm_pitch_change_reset.restype = ctypes.c_int
    kernel.fmpm_pitch_change_process.argtypes = [ctypes.c_void_p, ctypes.c_uint, pointer]
    kernel.fmpm_pitch_change_process.restype = None
    return kernel


def render(kernel, config, source, block, *, phase=0):
    state = ctypes.create_string_buffer(kernel.state_size())
    capacity = config.initial_age + TAP_SPACING + max(config.depth) + 1
    delay = (ctypes.c_float * capacity)(*([float("nan")] * capacity))
    for size, expected in ((capacity - 1, -1), (capacity, 0)):
        if kernel.fmpm_pitch_change_reset(state, ctypes.byref(config), delay, size) != expected:
            raise ValueError("Pitch Change history validation differs from its configured size")
    kernel.set_phase(state, phase)
    stereo = (ctypes.c_float * len(source))(*source)
    for start in range(0, FRAMES, block):
        samples = ctypes.cast(ctypes.byref(stereo, start * 8), ctypes.POINTER(ctypes.c_float))
        kernel.fmpm_pitch_change_process(state, min(block, FRAMES - start), samples)
    return stereo


def check_kernel(kernel, configurations):
    tone = [0.5 * math.sin(math.tau * 700 * frame / RATE) for frame in range(FRAMES) for _ in range(2)]
    for age, depth, step, gain, feedback, right_phase, descending, mono in configurations:
        config = PitchConfig(age, (ctypes.c_uint16 * 2)(*depth), step, gain, feedback, right_phase, descending, mono)
        output = render(kernel, config, tone, 61)
        if bytes(output) != bytes(render(kernel, config, tone, 256)):
            raise ValueError("Pitch Change changed with callback size")
        if not all(map(math.isfinite, output)):
            raise ValueError("Pitch Change read past its initialized history")
        if max(map(abs, output[4096:])) < .01:
            raise ValueError("Pitch Change produced silence")
        same_motion = depth[0] == depth[1] and descending in (0, 3) and right_phase == 0
        if (output[::2] == output[1::2]) != bool(mono or same_motion):
            raise ValueError("Pitch Change return does not follow its saved stereo motion")

    # Freeze the sawtooth in the middle of its overlap. The two strands
    # then sum to 1.25x, and unequal input channels feed a common history.
    fixed = PitchConfig(5, (ctypes.c_uint16 * 2)(672, 672), 0, 32767, 0, 0, 0, 0)
    source = [0.125, 0.375] * FRAMES
    output = render(kernel, fixed, source, 127, phase=20480 << 6)
    expected = 0.25 * 1.25 * (32767 * 32766 / 32768**2)
    if max(abs(x - expected) for x in output[-2048:]) > 1e-6:
        raise ValueError("Pitch Change overlap or input mixing differs from the MEG.")
    print("Verified both read heads, their overlap, history bounds, stereo output and block independence.")


def check_routes(reference, candidate, directory):
    def capture(host, name, program, send, ending="wait 620"):
        script = phrase(program, send, ending).replace("wav wind.wav", "midi TRS B0 5D 00\nwav wind.wav")
        return record(host, directory, name, script)

    insert_off = capture(candidate, "whelk-bas", 56, 0)
    insert_on = capture(candidate, "whelk-bas-cc94", 56, 127)
    if insert_off != insert_on or stereo_difference(sample_span(insert_off, 85, 210)) <= 4:
        raise ValueError("WhelkBas's stereo insert depends on CC94 or failed to play")
    panic = capture(candidate, "whelk-bas-reset", 56, 0, "midi TRS B0 78 00\nwait 620")
    if any(left or right for left, right in sample_span(panic, 260, 820)):
        raise ValueError("All Sound Off retained Pitch Change history")
    system_off = capture(candidate, "jazz-gtr-off", 73, 0)
    system_on = capture(candidate, "jazz-gtr-on", 73, 127)
    if system_off != capture(reference, "jazz-gtr-reference", 73, 0):
        raise ValueError("CC94 zero did not leave the system patch's prior dry signal")
    if stereo_difference(sample_span(system_on, 85, 210)) <= 4 or system_off == system_on:
        raise ValueError("CC94 failed to open the stereo Pitch Change return")
    print("Verified independent insert, live system CC94, and All Sound Off.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("research", type=Path)
    parser.add_argument("reverb_bank", type=Path)
    args = parser.parse_args()
    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    lengths = [packed_history_samples(row) for row in bank_records(args.reverb_bank, b"DENSITY2")]
    records, configurations, _ = load_pitch_change(list(patch_settings(rom)), lengths, rom, args.research)
    with TemporaryDirectory(prefix="fmpm-pitch-check-") as folder:
        directory = Path(folder)
        check_kernel(load_kernel(directory), configurations)
        check_routes(args.reference.resolve(), args.candidate.resolve(), directory)
        compare_bank(args.reference.resolve(), args.candidate.resolve(), directory,
                     {divmod(index, 128) for index in records})


if __name__ == "__main__":
    main()

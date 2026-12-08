#!/usr/bin/env python3
"""Compare the factory voices' controller curves with the original Yamaha H8."""

import argparse
import ctypes
from math import sqrt
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from capture_factory_reverb import capture_class
from check_fm1_reverb import record
from check_nrpn import execute
from pack_factory import factory_records, modulation_tables
from probe_vl70m_portamento import pitch
from probe_vl70m_wind import VOICE_CONTROLS


PROJECT = Path(__file__).resolve().parent.parent
ELEMENT = 0x204DAC
PART_EXTRA = 0x204D80
SOURCES = 0x205349
PRESSURE, CENTERED, AMOUNT, OFFSET = range(4)
# Pressure, filter, amplitude, embouchure, tonguing, scream, breath noise,
# growl, throat formant, harmonic enhancer, damping and absorption.
ASSIGNMENTS = ((0x0B, PRESSURE), (0x0F, AMOUNT), (0x13, PRESSURE), (0x17, CENTERED),
               (0x1D, PRESSURE), (0x21, OFFSET), (0x25, OFFSET), (0x29, OFFSET),
               (0x2D, OFFSET), (0x31, PRESSURE), (0x35, PRESSURE), (0x39, PRESSURE))


def compile_transforms(directory):
    target = directory / "controller-curves.so"
    firmware = PROJECT / "firmware"
    sources = (firmware / name for name in ("control_math.c", "envelope.c", "preset.c"))
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-fPIC", "-shared",
                    *sources, "-o", target], check=True)
    library = ctypes.CDLL(str(target))
    library.fmpm_assigned_control.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_char_p,
                                             ctypes.c_uint, ctypes.c_int, ctypes.c_bool]
    library.fmpm_part_control.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint,
                                         ctypes.c_int, ctypes.c_int]
    return library


def verify_elements(cpu, rom, library):
    elements = [record[-0x56B:] for record in factory_records(rom)]
    tables = modulation_tables(rom)
    sources = bytearray(128)
    count = 0
    for offset, kind in ASSIGNMENTS:
        size = 6 if kind == CENTERED else 4
        for descriptor in sorted({element[offset:offset + size] for element in elements}):
            packed = bytes(offset) + descriptor
            source = descriptor[0]
            for i, byte in enumerate(descriptor):
                cpu.write(ELEMENT + offset + i, byte, 1)
            pedals = (False, True) if offset == 0x0F and source == 97 else (False,)
            for soft in pedals:
                cpu.write(0x20E97B, 4 if soft else 0, 1)
                for value in range(128):
                    sources[source] = value
                    cpu.write(SOURCES + source, value, 1)
                    cpu.r[0] = ((kind + 1) << 16) | offset
                    execute(cpu, 0x2E3B0)
                    expected = ctypes.c_int8(cpu.r[0]).value
                    actual = library.fmpm_assigned_control(tables, packed, bytes(sources), offset, kind, soft)
                    if actual != expected:
                        raise ValueError(f"Element {offset:02x} ({descriptor.hex()}), value {value}, "
                                         f"soft {soft}: C {actual}, H8 {expected}")
                    count += 1
    print(f"Matched the H8 in {count:,} cases covering all factory controller curves.", flush=True)


def verify_part_modifiers(cpu, library):
    source = 13
    sources = bytearray(128)
    depths = (-64, -48, -32, -16, -1, 0, 1, 4, 12, 16, 31, 48, 60, 63)
    cpu.write(PART_EXTRA, source, 1)
    count = 0
    for kind in (PRESSURE, CENTERED, OFFSET):
        for depth in depths:
            descriptor = bytes((source, 64 + depth))
            cpu.write(PART_EXTRA + 1, 64 + depth, 1)
            for value in range(128):
                sources[source] = value
                cpu.write(SOURCES + source, value, 1)
                for base in (0, 31, 64, 100, 127):
                    cpu.r[0], cpu.r[1] = (kind + 1) << 16, base
                    execute(cpu, 0x2E6CA)
                    expected = ctypes.c_int16(cpu.r[0]).value
                    actual = library.fmpm_part_control(descriptor, bytes(sources), 0, kind, base)
                    if actual != expected:
                        raise ValueError(f"Part modifier {kind}, depth {depth}, value {value}, "
                                         f"base {base}: C {actual}, H8 {expected}")
                    count += 1
    print(f"Matched the H8 in {count:,} part modifier cases.", flush=True)


def held_measurement(rate, frames):
    stable = frames[rate * 700 // 1000:rate * 900 // 1000]
    left = [sample[0] for sample in stable]
    stride = max(1, round(rate / 11025))
    reduced = [sum(left[i:i + stride]) / stride for i in range(0, len(left) - stride + 1, stride)]
    frequency, _ = pitch(reduced, rate / stride, 35, 1400)
    rms = sqrt(sum(sample * sample for sample in left) / len(left))
    return frequency, rms


def verify_held_gestures(simulator, directory):
    phrase = """wait 60
midi TRS C0 {program:02X} 00
wait 60
expect bank 0
expect program {program}
midi TRS B0 5B 00
midi TRS B0 5D 00
midi TRS B0 5E 00
midi TRS B0 02 6F
midi TRS {baseline}
wav wind.wav
midi TRS 90 3C 60
wait 450
midi TRS {gesture}
wait 500
expect note 60
expect gate 1
midi TRS 80 3C 00
wait 200
wavstop
expect note 128
expect engine_failed 0
"""
    for name, program, controller in VOICE_CONTROLS:
        baseline, gesture = (bytes((*controller, value)).ljust(3, b"\0").hex(" ").upper()
                             for value in (0, 127))
        rate, reference = record(simulator, directory, f"{program}-reference",
                                 phrase.format(program=program, baseline=baseline, gesture=baseline))
        candidate_rate, candidate = record(simulator, directory, f"{program}-gesture",
                                           phrase.format(program=program, baseline=baseline, gesture=gesture))
        prefix = rate * 400 // 1000
        if rate != candidate_rate or reference[:prefix] != candidate[:prefix]:
            raise ValueError(f"{name} changed before the held-note control arrived")
        frequency_before, rms_before = held_measurement(rate, reference)
        frequency_after, rms_after = held_measurement(rate, candidate)
        if frequency_before is None or frequency_after is None:
            raise ValueError(f"{name} lost a detectable periodic tone during the test")
        ratio = frequency_after / frequency_before
        if name == "Macro":
            if not 0.99 < ratio < 1.01 or rms_after < 2 * rms_before:
                raise ValueError("Macro CC16 did not change the held tone at the same pitch")
        elif ratio < 1.5:
            raise ValueError(f"{name} did not move to a higher register during the held note")
        print(f"{name}: {frequency_before:.1f} → {frequency_after:.1f} Hz, "
              f"{rms_before:.1f} → {rms_after:.1f} PCM RMS.", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="Local VL70-m reverse engineering checkout")
    parser.add_argument("--simulator", type=Path, help="Also replay three held-note gestures over simulated TRS")
    args = parser.parse_args()
    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    cpu = capture_class(args.research / "analysis")(rom, b"", b"")
    with TemporaryDirectory(prefix="fmpm-controller-curves-") as directory:
        library = compile_transforms(Path(directory))
        verify_elements(cpu, rom, library)
        verify_part_modifiers(cpu, library)
        if args.simulator:
            verify_held_gestures(args.simulator.resolve(), Path(directory))


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Check the Custom transition model against the VL70-m ROM and Expert Editor."""

import argparse
import ctypes
import csv
from math import exp
import os
from pathlib import Path
import re
import subprocess
from tempfile import TemporaryDirectory

from capture_factory_reverb import capture_class
from check_nrpn import execute


ROOT = Path(__file__).resolve().parents[1]
RATE = 44100


def check_rom(analysis, rom):
    cpu = capture_class(analysis)(rom, b"", b"")
    cases = [
        (0x46, 96, 0x23e7c, (0x40001a,)),
        (0x47, 50, 0x23e94, (0x400012, 0x400016)),
    ]
    for address, maximum, entry, ports in cases:
        for value in range(maximum + 1):
            cpu.write(0x204dac + address, value, 1)
            cpu.events.clear()
            execute(cpu, entry)
            expected = [(port, value // 2) for port in ports]
            if cpu.events != expected:
                raise ValueError(f"H8 transition speed writes at {address:#x}, {value}: {cpu.events}")
            if address == 0x46 and cpu.read(0x20e966, 2) != value // 2:
                raise ValueError("Crossfade rate cache differs from the H8 register write")
    print("VL70-m H8 register writes matched for all 148 legal parameter values.")


def check_note_transition(analysis, rom):
    # Stop after the note's rate restore and lane target write in the H8 handler.
    image = bytearray(rom)
    image[0x2a004:0x2a006] = b"\x54\x70"
    cpu = capture_class(analysis)(bytes(image), b"", b"")
    cpu.write(0x20d771, 0x21, 1)
    traces = 0
    for mode in range(3):
        for rate in (0, 10, 11, 48):
            for lane in (0, 1):
                for portamento in (0, 40):
                    cpu.write(0x20e98c, mode, 1)
                    cpu.write(0x20e97e, lane, 1)
                    cpu.write(0x20e97f, 0x20, 1)
                    cpu.write(0x204d75, portamento, 1)
                    cpu.write(0x20e966, rate, 2)
                    cpu.events.clear()
                    execute(cpu, 0x2a0e2)
                    expected = [(0x40001a, min(rate, 10))] if not portamento and mode < 2 else []
                    selected = 1 if mode == 2 else lane ^ (not portamento)
                    if cpu.events != expected or cpu.read(0x20e97e, 1) != selected:
                        raise ValueError(f"Unexpected H8 pre-transition rate for mode {mode}, portamento {portamento}")
                    cpu.events.clear()
                    cpu.r[4] = 0x400002
                    execute(cpu, 0x29fc2)
                    expected = [(0x40001a, rate), (0x400040, selected * 32767), (0x400006, 0xa121)] if mode < 2 else []
                    if cpu.events != expected:
                        raise ValueError(f"Unexpected H8 final rate and lane target for mode {mode}: {cpu.events}")
                    traces += 1
    print(f"VL70-m restored the selected speed before writing the lane target in {traces} traced note cases.")


def check_programs(analysis):
    mapped = ROOT / "firmware" / "dsp" / "coefficient_map.inc"
    indices = bytes(int(value, 16) for value in re.findall(r"0x[0-9a-f]+", mapped.read_text()))
    for mode in range(3):
        path = analysis / "dsp" / f"mode{mode}_planes.tsv"
        with path.open() as source:
            selectors = [int(row["plane_6"], 16) & 7 for row in csv.DictReader(source, delimiter="\t")]
        group = dict(zip(indices[mode * 256:mode * 256 + 256], selectors))
        if len(selectors) != 256 or 3 in selectors or selectors.count(5) != (mode != 2):
            raise ValueError(f"Unexpected interpolation groups in DSP mode {mode}")
        if mode != 2 and (selectors[0x21] != 5 or group[0xa4] != 5):
            raise ValueError(f"Crossfade group does not select the period blend in mode {mode}")
        for parameter in (0x82, 0xa5, 0x75, 0x4a, 0x8a, 0x07):
            if group[parameter] != 1:
                raise ValueError(f"DSP mode {mode} moved interpolation coefficient {parameter:#x}")
    print("All three DSP programs matched the rate selectors for the tested coefficients.")


def check_editor(analysis, rom):
    editor = analysis / "research/software/expert_editor_code"
    code = (editor / "CODE_12.bin").read_bytes()
    table = (editor / "Vtbl_128.bin").read_bytes()
    if table != rom[0xce08c:0xce88c]:
        raise ValueError("Yamaha Expert Editor and VL70-m exponent tables differ")
    # 68K CODE 12+3fae shows Fastest for zero. The millisecond branch
    # indexes the Q15 table with raw << 7, then uses SANE FDIV.
    operands = {0x3fe0: "ef4e", 0x4018: "487a0308", 0x4058: "486effe8486effdc3f3c0006a9eb",
                0x431c: "0000bb800fa000008000"}
    for offset, encoded in operands.items():
        value = bytes.fromhex(encoded)
        if code[offset:offset + len(value)] != value:
            raise ValueError(f"Expert Editor time conversion differs at CODE 12+{offset:x}")
    return table


WRAPPER = r'''
#include "dsp.c"
#include "synth.h"

void measure_transition(const struct fmpm_envelope_tables *tables, const uint8_t *initial,
                        const uint8_t *post, unsigned crossfade, unsigned interpolation,
                        float *output, unsigned count)
{
    static struct fmpm_dsp voice;
    fmpm_dsp_reset(&voice, 1, initial, post);
    fmpm_dsp_transition_speeds(&voice, fmpm_transition_step(tables, crossfade, 96),
                              fmpm_transition_step(tables, interpolation, 50));
    const unsigned slots[] = {PARAMETER_PERIOD_BLEND, PARAMETER_POST_CORRECTION_GAIN};
    for (unsigned i = 0; i < 2; ++i) {
        fmpm_dsp_parameter(&voice, slots[i], 0.0f, false);
        fmpm_dsp_parameter(&voice, slots[i], 0.75f, true);
    }
    for (unsigned frame = 0; frame < count; ++frame) {
        smooth(&voice);
        for (unsigned i = 0; i < 2; ++i)
            output[2 * frame + i] = float_from_bits(smooth_current(&voice, slots[i]));
    }
}
'''


def check_smoother(analysis, table, directory):
    wrapper = directory / "wrapper.c"
    wrapper.write_text(WRAPPER)
    library = directory / "timing.so"
    firmware = ROOT / "firmware"
    sources = sorted(src for src in firmware.glob("*.c") if src.name != "dsp.c")
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off",
                    "-DFMPM_EXPERIMENTAL_DSP", "-DFMPM_COMPENSATED_DSP", "-shared", "-fPIC",
                    "-I", firmware, wrapper, *sources, "-lm", "-o", library], check=True)
    loaded = ctypes.CDLL(str(library))
    transition = loaded.fmpm_transition_step
    transition.argtypes = [ctypes.c_char_p, ctypes.c_uint, ctypes.c_uint]
    transition.restype = ctypes.c_float
    measure = loaded.measure_transition
    measure.argtypes = [ctypes.c_char_p] * 3 + [ctypes.c_uint] * 2 + [ctypes.POINTER(ctypes.c_float), ctypes.c_uint]
    measure.restype = None
    lookup = table + bytes(256)
    engine = analysis / "standalone/vl_zig"
    initial = (engine / "synthesis_data.bin").read_bytes()
    post = (engine / "post_data.bin").read_bytes()

    def duration(value):
        # VL70-m transfers the even value to the rate register.
        scaled = (value & ~1) * 128
        index = 2 * (scaled & 1023)
        level = int.from_bytes(table[index:index + 2], "big") >> (scaled >> 10) if scaled else 32767
        return 32768 / (12000 * level)

    for maximum in (96, 50):
        for value in range(maximum + 1):
            target = 1 - exp(-1 / (RATE * duration(value)))
            if abs(transition(lookup, value, maximum) - target) > 2e-6:
                raise ValueError(f"Incorrect per-sample step at {value}")

    for crossfade, interpolation in ((0, 0), (9, 26), (28, 30), (71, 9), (96, 50)):
        frames = 2 + round(16 * max(duration(crossfade), duration(interpolation)) * RATE)
        output = (ctypes.c_float * (2 * frames))()
        measure(lookup, initial, post, crossfade, interpolation, output, frames)
        for lane, value in enumerate((crossfade, interpolation)):
            tau = duration(value)
            for frame in (1, round(tau * RATE), round(4 * tau * RATE)):
                target = 0.75 * (1 - exp(-frame / (tau * RATE)))
                actual = output[(frame - 1) * 2 + lane]
                if abs(actual - target) > 0.0003:
                    raise ValueError(f"Rendered coefficient at {value}, sample {frame}: {actual} versus {target}")
            if output[2 * (frames - 1) + lane] != 0.75:
                raise ValueError(f"Rendered coefficient at {value} did not reach its target")
        print(f"Custom crossfade {crossfade:2d} {1000*duration(crossfade):7.3f} ms, "
              f"interpolation {interpolation:2d} {1000*duration(interpolation):6.3f} ms.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path)
    root = parser.parse_args().research
    analysis = root / "analysis"
    rom = (root / "vl70m_swapped.bin").read_bytes()
    check_rom(analysis, rom)
    check_note_transition(analysis, rom)
    check_programs(analysis)
    table = check_editor(analysis, rom)
    with TemporaryDirectory(prefix="fmpm-transition-") as work:
        check_smoother(analysis, table, Path(work))

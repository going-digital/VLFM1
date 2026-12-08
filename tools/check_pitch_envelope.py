#!/usr/bin/env python3
"""Compare pitch-envelope initialization and stepping with the original H8."""

import argparse
import ctypes as C
from pathlib import Path
import os
import subprocess
from tempfile import TemporaryDirectory

from capture_factory_reverb import capture_class
from check_nrpn import PART, execute
from pack_factory import envelope_tables, factory_records, preset_tables


WRAPPER = """
#include "modulation.h"

static struct fmpm_preset preset;
static struct fmpm_pitch_envelope envelope;

int select_voice(const struct fmpm_preset_tables *tables, const uint8_t *record) {
    fmpm_preset_init(&preset, tables);
    return fmpm_preset_load(&preset, tables, record);
}

int curves(const struct fmpm_preset_tables *tables, uint8_t key, int16_t values[9]) {
    for (unsigned i = 0; i < 7; ++i)
        if (fmpm_preset_curve(&preset, tables, 51 + i, key, 0, values + i) != 0)
            return -1;
    values[7] = preset.element[0x35d];
    values[8] = preset.element[0x35e];
    return 0;
}

int start(const struct fmpm_preset_tables *tables, const struct fmpm_envelope_tables *rates,
          uint8_t key, uint8_t velocity, const uint8_t offsets[4]) {
    for (unsigned i = 0; i < 4; ++i)
        preset.part[0x62 + i] = offsets[i];
    return fmpm_pitch_envelope_init(&envelope, &preset, tables, rates, key, velocity);
}

const struct fmpm_pitch_envelope *state(void) { return &envelope; }
void release(void) { fmpm_pitch_envelope_release(&envelope); }
void step(void) { fmpm_pitch_envelope_step(&envelope, &preset); }
"""


class Envelope(C.Structure):
    _fields_ = [("level", C.c_int32), ("targets", C.c_int32 * 4), ("peak", C.c_int32),
                ("hold", C.c_int16), ("rates", C.c_int16 * 4), ("stage", C.c_uint8),
                ("inverted", C.c_bool)]


def compile_controller(folder):
    project = Path(__file__).resolve().parent.parent
    firmware = project / "firmware"
    source, library = folder / "bridge.c", folder / "bridge.so"
    source.write_text(WRAPPER)
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-shared", "-fPIC", "-I", firmware,
                    source, *(firmware / name for name in ("preset.c", "modulation.c", "envelope.c",
                                                          "control_math.c")), "-o", library], check=True)
    c = C.CDLL(str(library))
    c.select_voice.argtypes = [C.c_char_p, C.c_char_p]
    c.curves.argtypes = [C.c_char_p, C.c_uint8, C.POINTER(C.c_int16)]
    c.start.argtypes = [C.c_char_p, C.c_char_p, C.c_uint8, C.c_uint8, C.c_char_p]
    c.state.argtypes = c.release.argtypes = c.step.argtypes = []
    c.state.restype = C.POINTER(Envelope)
    c.release.restype = c.step.restype = None
    return c


def verify(research, c):
    rom = (research / "vl70m_swapped.bin").read_bytes()
    analysis = research / "analysis"
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    cpu = capture_class(analysis)(rom, ram, b"")
    tables, rates = preset_tables(rom), envelope_tables(rom)
    curve_addresses = (0x20CD46, 0x20CDC6, 0x20CE46, 0x20CEC6, 0x20CF46, 0x20CFC6, 0x20D046)
    offsets = (bytes((64, 64, 64, 64)), bytes((127, 106, 127, 98)), bytes((0, 3, 0, 22)))
    traced_programs = {8, 23, 33, 58, 130, 160, 200, 245}
    starts = traces = 0

    def read_signed(address, width):
        value = cpu.read(address, width)
        return C.c_int32(value).value if width == 4 else C.c_int16(value).value

    def compare_state(state, context):
        native = (read_signed(0x20E99A, 4), cpu.read(0x20E99E, 2),
                  bool(cpu.read(0x20E9A2, 2)), read_signed(0x20E9A0, 2))
        actual = (state.level, state.stage, state.inverted, state.hold)
        if native != actual:
            raise ValueError(f"{context}: envelope state C {actual}, H8 {native}")

    for index, record in enumerate(factory_records(rom)):
        if c.select_voice(tables, record) != 0:
            raise ValueError(f"Cannot load factory voice {index}")
        for key in (37, 60, 80):
            values = (C.c_int16 * 9)()
            if c.curves(tables, key, values) != 0:
                raise ValueError(f"Cannot decode pitch-envelope curves for voice {index}, key {key}")
            # Seed the ROM worker with the recovered curve values produced for this model key.
            cpu.write(0x20E97C, key, 1)
            for address, value in zip(curve_addresses, values):
                cpu.write(address + key, value & 255, 1)
            cpu.write(0x205109, values[7], 1)
            cpu.write(0x20510A, values[8], 1)
            for velocity in (30, 96, 127):
                for part in offsets:
                    context = f"Voice {index}, key {key}, velocity {velocity}, offsets {tuple(part)}"
                    for offset, value in enumerate(part):
                        cpu.write(PART + 0x62 + offset, value, 1)
                    cpu.r[0] = velocity
                    execute(cpu, 0x2C1A8)
                    if c.start(tables, rates, key, velocity, part) != 0:
                        raise ValueError(f"{context}: C envelope initialization failed")
                    state = c.state().contents
                    compare_state(state, context)
                    native = ([read_signed(0x20D866 + 4 * i, 4) for i in range(4)],
                              read_signed(0x20D87A, 4),
                              [read_signed(0x20D860 + 2 * i, 2) for i in range(3)])
                    actual = (list(state.targets), state.peak, list(state.rates)[1:])
                    if native != actual:
                        raise ValueError(f"{context}: targets, peak and rates C {actual}, H8 {native}")
                    starts += 1
                    if index in traced_programs:
                        for tick in range(192):
                            if tick == 128:
                                execute(cpu, 0x2C7F0)
                                c.release()
                            execute(cpu, 0x2C63E)
                            c.step()
                            compare_state(state, f"{context}, tick {tick}")
                        traces += 1
    print(f"Matched {starts:,} H8 pitch-envelope initializations and {traces} attack/release traces.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="Local VL70-m reverse engineering checkout")
    args = parser.parse_args()
    with TemporaryDirectory(prefix="fmpm-pitch-envelope-") as temporary:
        verify(args.research, compile_controller(Path(temporary)))


if __name__ == "__main__":
    main()

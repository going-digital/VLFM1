#!/usr/bin/env python3
"""Check VL70-m pedal receive switches and note-on soft-pedal behavior."""

import argparse
import ctypes
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from capture_factory_reverb import capture_class
from check_fm1_reverb import record
from check_nrpn import CHANGE, INIT_PARAMETERS, PART, PROJECT, compile_controller, execute
from check_reverb_layout import patch_settings
from pack_factory import factory_records, modulation_tables


def verify_receivers(cpu, controller, part):
    sources = 0x205349
    for cc, receive in ((65, 0x36), (67, 0x38)):
        for enabled in (0, 1):
            selected = bytearray(part)
            selected[receive] = enabled
            for offset, value in enumerate(selected):
                cpu.write(PART + offset, value, 1)
            execute(cpu, INIT_PARAMETERS)
            controller.reset(bytes(selected))
            cpu.write(sources + cc, 0, 1)
            for value in range(128):
                cpu.write(0x20E911, cc, 1)
                cpu.write(0x20E912, value, 1)
                execute(cpu, CHANGE)
                controller.change(cc, value)
                if (controller.read_source(cc) != cpu.read(sources + cc, 1) or
                        controller.read_part(0x60) != cpu.read(PART + 0x60, 1)):
                    raise ValueError(f"H8 receiver mismatch for CC{cc}={value}, receive={enabled}")
    print("Matched all 512 pedal controller and receive-switch combinations.", flush=True)


def compile_bias_check(directory):
    wrapper = directory / "pedal.c"
    wrapper.write_text('''#include "control_math.h"
unsigned amplitude(const uint8_t *element, unsigned velocity, unsigned pedal) {
    return fmpm_amplitude_velocity(element, (uint8_t)velocity, pedal != 0);
}
int filter(const struct fmpm_modulation_tables *tables, const uint8_t *element, unsigned velocity, unsigned pedal) {
    uint8_t sources[128] = {[97] = (uint8_t)velocity};
    return fmpm_assigned_control(tables, element, sources, 15, FMPM_MOD_AMOUNT, pedal != 0);
}
''')
    output = directory / "pedal.so"
    firmware = PROJECT / "firmware"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-shared", "-fPIC", "-I", firmware, wrapper,
                    *(firmware / name for name in ("control_math.c", "preset.c", "envelope.c")), "-o", output], check=True)
    library = ctypes.CDLL(str(output))
    library.amplitude.argtypes = [ctypes.c_char_p, ctypes.c_uint, ctypes.c_uint]
    library.amplitude.restype = ctypes.c_uint
    library.filter.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_uint, ctypes.c_uint]
    library.filter.restype = ctypes.c_int
    return library


def verify_velocity(cpu, library, rom):
    tables = modulation_tables(rom)
    count = 0
    for index, patch in enumerate(factory_records(rom)):
        element = patch[-0x56B:]
        for offset, value in enumerate(element):
            cpu.write(0x204DAC + offset, value, 1)
        for pedal in (0, 63, 64, 127):
            cpu.write(0x20538C, pedal, 1)
            execute(cpu, 0x2A598)
            enabled = pedal >= 64
            if bool(cpu.read(0x20E97B, 1) & 4) != enabled:
                raise ValueError("H8 latch differs at the pedal threshold")
            for velocity in (1, 32, 33, 64, 96, 127):
                cpu.r[0] = velocity
                execute(cpu, 0x2D124)
                if library.amplitude(element, velocity, enabled) != cpu.r[0] & 0xFFFF:
                    raise ValueError(f"Amplitude velocity differs for factory voice {index}, CC67={pedal}, vel={velocity}")
                # Only velocity-assigned cutoff depends on the newly latched flag.
                if element[15] == 97:
                    cpu.write(0x2053AA, velocity, 1)
                    cpu.r[0] = (3 << 16) | 15
                    execute(cpu, 0x2E3B0)
                    if library.filter(tables, element, velocity, enabled) != ctypes.c_int8(cpu.r[0]).value:
                        raise ValueError(f"Cutoff velocity differs for factory voice {index}, CC67={pedal}, vel={velocity}")
                count += 1
    print(f"Matched H8 note-on pedal behavior over {count:,} cases spanning all 256 factory voices.", flush=True)


def verify_playback(simulator, directory):
    notes = """wait 60
midi TRS C0 {program:02X} 00
midi TRS B0 5B 00
midi TRS B0 5E 00
midi TRS B0 41 00
midi TRS B0 02 70
{before}
wait 100
wav wind.wav
midi TRS 90 3C 60
wait 160
{held}
wait 210
midi TRS 80 3C 00
wait 150
midi TRS 90 3C 60
wait 300
midi TRS 80 3C 00
wait 90
wavstop
expect engine_failed 0
"""
    for name, program in (("SimpleBa", 6), ("AnaWave", 23), ("StoneHng", 4), ("Mad Tube", 0)):
        def take(label, before, held):
            return record(simulator, directory, label, notes.format(program=program, before=before, held=held))

        rate, clean = take("clean", "midi TRS B0 43 3F", "midi TRS B0 43 3F")
        _, engaged = take("engaged", "midi TRS B0 43 40", "midi TRS B0 43 40")
        _, late = take("late", "midi TRS B0 43 3F", "midi TRS B0 43 7F")
        _, lifted = take("lifted", "midi TRS B0 43 40", "midi TRS B0 43 00")
        split = rate * 500 // 1000
        if len(clean) <= split or not any(left or right for left, right in clean):
            raise ValueError(f"Missing test sound for {name}")
        responds = name != "Mad Tube"
        if clean[:split] != late[:split] or engaged[:split] != lifted[:split]:
            raise ValueError(f"Incorrect note-on pedal latch for {name}")
        if any((original != changed) != responds for original, changed in
               ((clean, engaged), (clean[split:], late[split:]), (engaged[split:], lifted[split:]))):
            raise ValueError(f"Unexpected audible pedal response for {name}")
    print("Verified that TRS CC67 affects the next attack, with unchanged audio on Mad Tube.", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="Local VL70-m reverse engineering checkout")
    parser.add_argument("--simulator", type=Path, help="FM-1 panel simulator built with --host")
    args = parser.parse_args()
    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    analysis = args.research / "analysis"
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    class PedalCapture(capture_class(analysis)):
        def extend_opcode(self, pc):
            code = self.rom[pc:pc + 4]
            if code[0] == 0x7D and code[2] in (0x70, 0x72):
                address = self.r[code[1] >> 4] & 0xFFFFFF
                bit = 1 << (code[3] >> 4)
                value = self.read(address, 1)
                self.write(address, value | bit if code[2] == 0x70 else value & ~bit, 1)
                self.pc = pc + 4
                return True
            return super().extend_opcode(pc)
    part, effects = next(patch_settings(rom))
    image = bytearray(rom)
    for entry in (0x20FC4, 0x20300):
        image[entry:entry + 2] = b"\x54\x70"
    cpu = PedalCapture(bytes(image), ram, effects)
    with TemporaryDirectory(prefix="fmpm-soft-pedal-") as tmp:
        directory = Path(tmp)
        verify_receivers(cpu, compile_controller(directory), part)
        verify_velocity(cpu, compile_bias_check(directory), rom)
        if args.simulator:
            verify_playback(args.simulator.resolve(), directory)


if __name__ == "__main__":
    main()

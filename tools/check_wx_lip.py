#!/usr/bin/env python3
"""Compare the FM-1 WX Expand curve and smoother with the VL70-m H8 ROM."""

import argparse
import ctypes
import os
from pathlib import Path
import subprocess
import tempfile

from capture_factory_reverb import capture_class
from check_nrpn import PART, PROJECT, compile_controller, execute
from check_reverb_layout import patch_settings


def check_normal_reset(cpu, part, controller):
    for offset, value in enumerate(part):
        cpu.write(PART + offset, value, 1)
    controller.reset(bytes(part))
    # Normal bend dispatch, followed by the native CC121 handler and pitch sampler.
    cpu.write(0x205326, 0, 1)
    for msb in (0, 64, 127):
        for lsb in range(128):
            for reset in (0, 1):
                cpu.write(0x20E911, lsb, 1)
                cpu.write(0x20E912, msb, 1)
                execute(cpu, 0x20994)
                controller.message(0xE0, lsb, msb)
                cpu.write(0x20E912, reset, 1)
                execute(cpu, 0x20B0A)
                controller.change(121, reset)
                execute(cpu, 0x2E342)
                native = (cpu.read(0x20D8F8, 2) + 8192) & 0xFFFF
                actual = 128 * controller.read_source(98) + controller.read_source(99)
                expected = 128 * (msb if reset else 64) + lsb
                if native != expected or actual != expected:
                    raise ValueError(f"Normal bend {msb}/{lsb} after CC121 {reset}: H8 {native}, C {actual}")
    print("Normal pitch bend matched the H8 in 768 reset tests, including all 128 retained LSB values.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="VL70m reverse engineering checkout")
    args = parser.parse_args()
    rom = bytearray((args.research / "vl70m_swapped.bin").read_bytes())
    part, _ = next(patch_settings(rom))
    analysis = args.research / "analysis"
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    capture = capture_class(analysis)
    # Return from the MIDI enqueue call with its arguments intact.
    rom[0x1948:0x194A] = b"\x54\x70"
    cpu = capture(bytes(rom), ram, b"")
    cpu.write(0x205326, 1, 1)
    cpu.write(0x20DF5C, 1, 1)
    cpu.write(0x20E914, 2, 2)
    cpu.write(0x20E910, 0xE0, 1)
    for msb in range(128):
        for lsb in (0, 127):
            cpu.write(0x20E911, lsb, 1)
            cpu.write(0x20E912, msb, 1)
            cpu.write(0x207A92, 0xFF, 1)
            execute(cpu, 0x20994)
            if cpu.read(0x207A92, 1) != rom[0x49E47 + msb]:
                raise ValueError(f"WX curve differs at MSB {msb}, LSB {lsb}")

    with tempfile.TemporaryDirectory(prefix="fmpm-wx-lip-") as tmp:
        firmware = PROJECT / "firmware"
        library = Path(tmp) / "wx_lip.so"
        subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-shared", "-fPIC",
                        "-I", firmware, *(firmware / name for name in
                                          ("pitch.c", "modulation.c", "envelope.c", "preset.c",
                                           "control_math.c")),
                        "-o", library], check=True)
        pitch = ctypes.CDLL(str(library))
        step, bend = pitch.fmpm_wx_lip_step, pitch.fmpm_wx_lip_bend
        step.argtypes = [ctypes.c_uint8, ctypes.c_uint8]
        step.restype = ctypes.c_uint8
        bend.argtypes = [ctypes.c_uint8]
        bend.restype = ctypes.c_uint16
        for current in range(128):
            for target in range(128):
                cpu.write(0x207A92, target, 1)
                cpu.write(0x207A93, current, 1)
                execute(cpu, 0x18B6)
                moved = cpu.read(0x207A93, 1)
                if step(current, target) != moved:
                    raise ValueError(f"WX smoother differs at {current} -> {target}")
                if moved != current:
                    expected = ((cpu.r[2] & 127) << 7) | (cpu.r[1] & 127)
                    if bend(moved) != expected:
                        raise ValueError(f"WX bend encoding differs at {moved}")
        print("Matched the H8 curve, all 16,384 smoothing steps, and their emitted pitch bends.")
        check_normal_reset(cpu, part, compile_controller(Path(tmp)))


if __name__ == "__main__":
    main()

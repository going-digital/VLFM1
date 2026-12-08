#!/usr/bin/env python3
"""Verify VL70-m note velocity and the FM-1 sensed keyboard variant."""

import argparse
from pathlib import Path
import tempfile

from capture_factory_reverb import capture_class
from check_fm1_reverb import record
from check_nrpn import PART, compile_controller, execute
from check_reverb_layout import patch_settings


def check_h8(research, directory):
    rom = (research / "vl70m_swapped.bin").read_bytes()
    analysis = research / "analysis"
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    capture = capture_class(analysis)
    controller = compile_controller(directory)
    settings = list(patch_settings(rom))
    curves = {tuple(part[0x0C:0x0E]): (part, effects) for part, effects in settings}
    for part, effects in curves.values():
        cpu = capture(rom, ram, effects)
        for offset, value in enumerate(part):
            cpu.write(PART + offset, value, 1)
        cpu.write(0x205328, 48, 1)
        cpu.write(0x205329, 80, 1)
        controller.reset(bytes(part))
        for raw in range(1, 128):
            cpu.r[0] = raw
            execute(cpu, 0x20A94)
            velocity = cpu.r[0] & 0xFF
            execute(cpu, 0x5DAA)
            breath = cpu.r[0] & 0xFF
            controller.change(2, 121)
            if controller.play(60, raw, 0) != velocity or controller.read_source(2) != 121:
                raise ValueError(f"Wind note velocity or breath differs at input {raw}")
            controller.play(60, 0, 0)
            if controller.play(60, raw, 1) != velocity or controller.read_source(2) != breath:
                raise ValueError(f"Keyboard note velocity or breath differs at input {raw}")
            if controller.read_source(97) != velocity:
                raise ValueError(f"Velocity modulation source differs at input {raw}")
            controller.play(60, 0, 1)
    print(f"Matched H8 for all 127 note velocities on each of {len(curves)} distinct factory curves.")


KEYS = """wait 100
wav wind.wav
key 7 down 34
wait 100
expect note 60
expect raw_velocity 34
expect velocity 34
expect breath 57
key 7 up
wait 80
key 7 down 104
wait 100
expect note 60
expect raw_velocity 104
expect velocity 104
expect breath 110
midi TRS B0 02 33
wait 20
expect breath 110
midi TRS 90 42 40
wait 60
expect note 66
expect velocity 64
expect breath 51
key 7 up
key 5 down 72
wait 60
expect note 66
midi TRS 80 42 00
wait 60
expect note 128
key 5 up
wait 40
key 7 down 34
wait 50
key 8 down 104
wait 50
expect note 61
expect breath 110
key 8 up
wait 50
expect note 60
expect breath 110
key 7 up
wait 50
expect note 128
midi TRS C0 1B 00
wait 50
key 7 down 34
wait 100
expect note 60
expect raw_velocity 34
expect velocity 81
expect breath 92
key 7 up
wait 50
expect note 128
midi TRS C0 00 00
wait 50
key 23 down 60
wait 100
expect note 76
expect raw_velocity 58
expect breath 75
key 23 up
wait 80
key 23 down 106
wait 100
expect note 76
expect raw_velocity 107
expect breath 112
key 23 up
wait 60
expect note 128
wavstop
expect engine_failed 0
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path)
    parser.add_argument("--simulator", type=Path, help="FM-1 panel simulator built with --experimental-key-velocity")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="fmpm-key-velocity-") as folder:
        directory = Path(folder)
        check_h8(args.research, directory)
        if args.simulator:
            rate, stereo = record(args.simulator.resolve(), directory, "keys", KEYS)
            peak = max(abs(value) for pair in stereo[:rate * 65 // 100] for value in pair)
            if peak < 20:
                raise ValueError("Onboard notes did not produce audio")
            print("Verified analog-row velocity, top-row contact velocity, legato, wind takeover and a factory velocity correction.")


if __name__ == "__main__":
    main()

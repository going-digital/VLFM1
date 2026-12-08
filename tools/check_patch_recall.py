#!/usr/bin/env python3
"""Verify Yamaha factory recall's note reset and retained MIDI controls."""

import argparse
from pathlib import Path
import tempfile

from capture_factory_reverb import capture_class
from check_fm1_reverb import record
from check_nrpn import PART, execute
from check_reverb_layout import patch_settings
from pack_factory import factory_records


def check_rom(research):
    analysis = research / "analysis"
    rom = bytearray((research / "vl70m_swapped.bin").read_bytes())
    records = list(factory_records(rom))
    parts = [part for part, _ in patch_settings(rom)]
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    # Keep the native allocator and patch loader. Bypass LCD/task locking and
    # hardware engine delivery, and omit the matching bulk-unlock instruction.
    for entry in (0x3B06, 0x20DBC, 0x20D84, 0x04E74):
        rom[entry:entry + 2] = b"\x54\x70"
    rom[0x22898:0x2289C] = b"\0\0\0\0"
    cpu = capture_class(analysis)(bytes(rom), ram, b"")
    count = 0
    for voice_mode in (0, 1):
        cpu.write(0x205333, voice_mode, 1)
        for bank in (0, 1):
            cpu.write(0x20A15C, bank, 1)
            for program in (0, 63, 127):
                cpu.write(0x20A15D, program, 1)
                for hold in (0, 127):
                    active = ((0x20AEEE, 2, 67, 255), (0x20AEF8, 2, 60, 65535),
                              (0x20AEFA, 2, 67, 65535), (0x20E916, 1, hold != 0, 0))
                    retained = ((0x205389, 1, hold, hold), (0x20534B, 1, 104, 104),
                                (0x2053AB, 1, 72, 72), (0x2053AC, 1, 17, 17))
                    for address, width, before, _ in (*active, *retained):
                        cpu.write(address, before, width)
                    execute(cpu, 0x22760, limit=200_000)
                    name = bytes(cpu.read(0x204D9D + i, 1) for i in range(8))
                    if name != records[bank * 128 + program][:8]:
                        raise ValueError(f"Wrong H8 factory program at {bank + 1}/{program + 1}")
                    for address, width, _, after in (*active, *retained):
                        if cpu.read(address, width) != after:
                            raise ValueError(f"Unexpected H8 recall state at {address:06x}")
                    count += 1
    print(f"H8 factory recall cleared held notes and kept Hold 1, breath and bend in all {count} cases.")

    misc = 0x204D80
    modifiers = bytes((2, 82, 13, 41, 4, 99, 16, 50, 96, 83, 98, 56, 1, 40, 97, 80, 11, 90, 2, 81))
    scale_edit = bytes((48, 12, 84, 110))
    factory_scale = bytes((60, 64, 60, 64))
    part_offsets = (8, 9, 10, 0x0C, 0x0D, 0x0F, 0x10, *range(0x3A, 0x46), 0x60, 0x61,
                    *range(0x15, 0x1D), *range(0x62, 0x66), *range(0x69, 0x6C))
    part_edit = bytes((88, 3, 4, 85, 72, 23, 90, *range(43, 55), 0, 81, *range(74, 89)))
    for mode in (0, 1):
        cpu.write(0x205333, mode, 1)
        for index in range(256):
            bank, program = divmod(index, 128)
            for offset, value in enumerate(modifiers + scale_edit, 3):
                cpu.write(misc + offset, value, 1)
            for offset, value in zip(part_offsets, part_edit):
                cpu.write(PART + offset, value, 1)
            cpu.write(0x20A15C, bank, 1)
            cpu.write(0x20A15D, program, 1)
            execute(cpu, 0x22760, limit=200_000)
            actual = bytes(cpu.read(misc + offset, 1) for offset in range(3, 0x1B))
            if actual != modifiers + factory_scale:
                raise ValueError(f"H8 Common Misc recall differs for {mode=}, {bank=}, {program=}")
            expected = bytes(parts[index][offset] for offset in part_offsets) if mode == 1 else part_edit
            if bytes(cpu.read(PART + offset, 1) for offset in part_offsets) != expected:
                raise ValueError(f"H8 Common Part recall differs for {mode=}, {bank=}, {program=}")
    print("All 512 H8 factory recalls kept the controller pairs and reset amplitude and filter scaling.")
    print("All 256 H8 VOICE recalls reset the tested Common Part edits. VL-XG kept its part settings.")


def check_audio(simulator, directory):
    script = """wait 80
wav wind.wav
midi TRS B0 5B 7F
midi TRS B0 02 71
midi TRS B0 40 7F
midi TRS E0 11 48
midi TRS 90 3C 60
wait 250
midi TRS 80 3C 00
wait 250
expect note 60
midi TRS B0 20 07
midi TRS C0 02 00
wait 30
expect program 0
expect note 60
midi TRS B0 20 00
{}
wait 300
expect note 128
expect gate 0
expect breath 113
expect pitch_bend 9233
wavstop
midi TRS 90 41 60
midi TRS 80 41 00
wait 30
expect note 65
midi TRS B0 40 00
wait 30
expect note 128
expect engine_failed 0
"""
    for name, command in (("MIDI", "midi TRS C0 00 00"), ("panel", "turn PRESET 1")):
        rate, frames = record(simulator, directory, name, script.format(command))
        if not any(left or right for left, right in frames[270 * rate // 1000:470 * rate // 1000]):
            raise ValueError(f"{name} recall test did not start with an audible held note")
        if any(left or right for left, right in frames[690 * rate // 1000:]):
            raise ValueError(f"{name} recall retained audio from the previous patch")
    print("Same-program MIDI recall and a panel program change cleared the sustained voice and stereo tail.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="VL70m reverse engineering checkout")
    parser.add_argument("--simulator", type=Path, help="FM-1 host simulator with reverb")
    args = parser.parse_args()
    check_rom(args.research)
    if args.simulator:
        with tempfile.TemporaryDirectory(prefix="fmpm-recall-") as directory:
            check_audio(args.simulator.resolve(), Path(directory))


if __name__ == "__main__":
    main()

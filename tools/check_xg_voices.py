#!/usr/bin/env python3
"""Verify VL-XG factory aliases with the Yamaha ROM and FM-1 panel simulator."""

import argparse
import filecmp
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from capture_factory_reverb import capture_class
from check_fm1_reverb import record
from check_nrpn import PART, execute
from pack_factory import factory_records, xg_voices


def check_rom(research):
    rom = (research / "vl70m_swapped.bin").read_bytes()
    records = list(factory_records(rom))
    expected = {program: (mask, targets) for program, mask, targets in xg_voices(rom)}
    cpu = capture_class(research / "analysis")(rom, b"", b"")
    tried, valid = 0, {}
    for msb in (81, 97):
        for lsb in range(111, 121):
            for program in range(128):
                cpu.write(PART + 1, msb, 1)
                cpu.write(PART + 2, lsb, 1)
                cpu.write(PART + 3, program, 1)
                execute(cpu, 0x3BC0)
                bank = cpu.read(0x20A15C, 1)
                resolved = None if bank == 255 else 128 * bank + cpu.read(0x20A15D, 1)
                target = None
                if 112 <= lsb <= 119 and program in expected:
                    mask, targets = expected[program]
                    if msb == 81 or mask & (1 << (lsb - 112)):
                        target = targets[lsb - 112]
                if resolved != target or bank not in (0, 1, 255):
                    raise ValueError(f"H8 alias {msb}/{lsb}/{program} disagrees with the generated factory map")
                if target is not None:
                    valid[msb, lsb, program] = target
                tried += 1
    print(f"Matched {tried:,} H8 bank requests. {len(valid)} addresses select {len(set(valid.values()))} factory voices.",
          flush=True)
    return valid, records


def check_native_recall(research, valid, records):
    analysis = research / "analysis"
    image = bytearray((research / "vl70m_swapped.bin").read_bytes())
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    # Keep bank resolution, note allocation and voice loading. Skip engine
    # delivery and panel/task notification, which need hardware peripherals.
    for entry in (0x20DBC, 0x20D84, 0x04E74, 0x21270):
        image[entry:entry + 2] = b"\x54\x70"
    image[0x22898:0x2289C] = bytes(4)
    rom = bytes(image)
    capture = capture_class(analysis)

    def recall(address, target):
        cpu = capture(rom, ram, b"")
        cpu.write(0x205333, 0, 1)  # MIDI-driven (VL-XG) bank resolver.
        for offset, value in enumerate(address, 1):
            cpu.write(PART + offset, value, 1)
        cpu.write(0x20AEEE, 60, 2)
        cpu.write(0x20E916, 1, 1)  # Hold 1 has latched the previous note.
        retained = ((0x20534B, 104), (0x205389, 127), (0x2053AB, 72), (0x2053AC, 17))
        for location, value in retained:
            cpu.write(location, value, 1)
        execute(cpu, 0x22760, limit=200_000)
        if cpu.read(0x20AEEE, 2) != 255 or cpu.read(0x20E916, 1) != 0:
            raise ValueError(f"H8 alias {address} retained the previous note")
        if any(cpu.read(location, 1) != value for location, value in retained):
            raise ValueError(f"H8 alias {address} changed breath, bend or Hold 1")
        name = bytes(cpu.read(0x204D9D + i, 1) for i in range(8))
        if target is None:
            element = bytes(cpu.read(location, 1) for location in range(0x204DAC, 0x205317))
            if cpu.read(0x20A15C, 1) != 255 or name != b"Silence " or element != rom[0xCC9BE:0xCCF29]:
                raise ValueError(f"H8 unmapped address {address} did not load Silence")
            return None
        if name != records[target][:8]:
            raise ValueError(f"H8 alias {address} recalled the wrong voice: {name!r}")
        if tuple(cpu.read(PART + i, 1) for i in range(1, 4)) != address:
            raise ValueError(f"H8 alias {address} lost its requested bank or program")
        # Compare the loaded part, voice common and element bytes. The three
        # MIDI address bytes above intentionally differ from direct recall.
        return bytes(cpu.read(location, 1) for location in range(PART + 4, 0x205317))

    direct = {target: recall((33, *divmod(target, 128)), target) for target in sorted(set(valid.values()))}
    for address, target in valid.items():
        if recall(address, target) != direct[target]:
            raise ValueError(f"H8 alias {address} loaded different settings from its factory address")
    for address in ((81, 111, 96), (81, 112, 0), (97, 112, 96)):
        if address in valid:
            raise ValueError(f"Expected {address} to be unmapped")
        recall(address, None)
    print(f"The H8 loaded the same voice state for all {len(valid)} aliases and kept breath, bend and Hold 1.",
          flush=True)
    print("The H8 cleared the held note and loaded Silence for three unmapped addresses.", flush=True)


def selection(msb, lsb, program):
    return (f"midi TRS B0 00 {msb:02X}\nmidi TRS B0 20 {lsb:02X}\nmidi TRS C0 {program:02X} 00\nwait 20\n")


def record_alias_bank(simulator, directory, valid, alias):
    directory.mkdir()
    path = directory / "bank.txt"
    wav = directory / "bank.wav"
    with path.open("w") as panel:
        panel.write("wait 100\nmidi TRS B0 02 68\nmidi TRS B0 40 7F\nmidi TRS E0 11 48\n")
        panel.write("midi TRS 90 3C 60\nmidi TRS 80 3C 00\nwait 5\nexpect note 60\nwav bank.wav\n")
        for address, target in valid.items():
            bank, program = divmod(target, 128)
            panel.write(selection(*(address if alias else (33, bank, program))))
            panel.write(f"expect bank {bank}\nexpect program {program}\nexpect note 128\n")
            panel.write("expect breath 104\nexpect hold 127\nexpect pitch_bend 9233\n")
            panel.write("peakreset\nmidi TRS 90 3C 60\nwait 140\nmidi TRS E0 21 46\nwait 80\n")
            panel.write("expect peak_db_min -80\nmidi TRS E0 11 48\nmidi TRS 80 3C 00\nwait 5\nexpect note 60\n")
        panel.write("wavstop\nexpect engine_failed 0\n")
        if alias:
            # Check that a subsequent Program Change still uses the selected alias bank.
            panel.write(selection(81, 113, 22))
            panel.write("midi TRS C0 1A 00\nwait 20\n")
            bank, program = divmod(valid[81, 113, 26], 128)
            panel.write(f"expect bank {bank}\nexpect program {program}\nexpect engine_failed 0\n")
    result = subprocess.run([simulator, path, directory], stdout=subprocess.PIPE, text=True)
    if result.returncode:
        failures = "\n".join(line for line in result.stdout.splitlines() if "FAIL" in line)
        raise ValueError(f"FM-1 {directory.name} bank replay failed:\n{failures}")
    return wav


def check_panel(simulator, directory, valid):
    direct = record_alias_bank(simulator, directory / "factory", valid, False)
    aliases = record_alias_bank(simulator, directory / "aliases", valid, True)
    if not filecmp.cmp(direct, aliases, shallow=False):
        raise ValueError("The VL-XG bank replay differed from direct factory playback")
    print(f"All {len(valid)} FM-1 alias phrases matched direct playback byte for byte, with breath, bend and Hold 1 retained.",
          flush=True)
    no_recall = "wait 60\n" + selection(81, 112, 96) + """midi TRS B0 02 70
midi TRS 90 3C 60
wait 40
expect note 60
""" + selection(97, 112, 96) + "expect bank 0\nexpect program 0\nexpect note 60\n"
    no_recall += selection(81, 111, 96) + "expect program 0\nexpect note 60\nexpect engine_failed 0\n"
    record(simulator, directory, "unmapped", no_recall + "wav wind.wav\nwait 10\nwavstop\n")
    print("Unmapped addresses kept the sounding note in the FM-1 development build.", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="Local VL70-m reverse engineering checkout")
    parser.add_argument("--simulator", type=Path, help="FM-1 panel simulator built with --host")
    args = parser.parse_args()
    valid, records = check_rom(args.research)
    check_native_recall(args.research, valid, records)
    if args.simulator:
        with TemporaryDirectory(prefix="fmpm-vl-xg-") as folder:
            check_panel(args.simulator.resolve(), Path(folder), valid)


if __name__ == "__main__":
    main()

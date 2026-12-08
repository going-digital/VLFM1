#!/usr/bin/env python3
"""Check Yamaha CC10 with the H8 controller and the FM-1 panel simulator."""

import argparse
from pathlib import Path
import tempfile

from capture_factory_reverb import capture_class
from check_fm1_delay import phrase, sample_span
from check_fm1_reverb import record
from check_nrpn import CHANGE, PART, compile_controller, execute
from check_reverb_layout import patch_settings


def check_controller(research, directory):
    rom = (research / "vl70m_swapped.bin").read_bytes()
    part, effects = next(patch_settings(rom))
    analysis = research / "analysis"
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    image = bytearray(rom)
    for entry in (0x20FC4, 0x20300):
        image[entry:entry + 2] = b"\x54\x70"
    capture = capture_class(analysis)
    controller = compile_controller(directory)
    for receive in (1, 0):
        cpu = capture(bytes(image), ram, effects)
        part[0x33] = receive
        for offset, value in enumerate(part):
            cpu.write(PART + offset, value, 1)
        controller.reset(bytes(part))
        for cc, value in [(10, value) for value in range(128)] + [(121, 0)]:
            cpu.write(0x20E911, cc, 1)
            cpu.write(0x20E912, value, 1)
            controller.change(cc, value)
            execute(cpu, CHANGE)
            native = cpu.read(PART + 0x0E, 1)
            if controller.read_part(0x0E) != native:
                raise ValueError(f"Pan receive={receive}, CC{cc} {value}: expected part value {native}")
            if receive and cc == 10:
                gains = tuple(cpu.read(address, 1) for address in (0x207AB0, 0x207AB1))
                if gains != (rom[0xC6570 + native], rom[0xC65F0 + native]):
                    raise ValueError(f"CC10 {value} differs from the native pan tables")
                delay = rom[0xC64F0 + part[0x14]]
                sends = tuple(cpu.read(address, 1) for address in (0x20A8C6, 0x20A8C7))
                if sends != tuple(min(255, code + delay) for code in gains):
                    raise ValueError(f"CC10 {value} differs from the native system delay sends")
    print("Matched the H8 across 258 CC updates, covering both pan receive settings and controller reset.")


def check_output(simulator, directory, effects):
    # The full-effects build recalls Mad Tube with a nonzero Chorus send.
    dry = phrase(1, 0, "wait 470").replace("midi TRS B0 5B 00\n", "midi TRS B0 5B 00\nmidi TRS B0 5D 00\n")

    def capture(script, pan):
        command = f"midi TRS B0 0A {pan:02X}\n"
        return record(simulator, directory, f"pan-{pan}", script.replace("wav wind.wav\n", command + "wav wind.wav\n"))

    left = capture(dry, 0)
    right = capture(dry, 127)
    center = capture(dry, 64)
    reset = capture(dry.replace("wav wind.wav", "midi TRS B0 79 00\nwav wind.wav")
                    .replace("midi TRS 90", "midi TRS B0 02 72\nmidi TRS 90"), 0)
    for result, channel in ((left, 0), (right, 1), (reset, 0)):
        samples = sample_span(result, 50, 200)
        if any(frame[1 - channel] for frame in samples) or max(abs(frame[channel]) for frame in samples) < 10:
            raise ValueError("Hard pan did not isolate the intended output")
    if any(left != right for left, right in sample_span(center, 50, 200)):
        raise ValueError("Centered playback was unequal")
    if capture(dry, 1) != left:
        raise ValueError("CC10 values 0 and 1 differed")

    # Program Change restores this factory program's centered pan.
    recall = dry.replace("midi TRS C0", "midi TRS B0 0A 00\nmidi TRS C0")
    if record(simulator, directory, "factory-pan", recall) != center:
        raise ValueError("Program Change did not recall the factory pan")
    if not effects:
        print("Verified TRS hard pan, center, and factory recall with effects disabled.")
        return

    reverb = dry.replace("5B 00", "5B 7F")
    wet_left = capture(reverb, 0)
    wet_right = capture(reverb, 127)
    for channel, wet in ((0, wet_right), (1, wet_left)):
        tail = sample_span(wet, 105, 200)
        if max(abs(frame[channel]) for frame in tail) < 2:
            raise ValueError("Panning the direct voice muted the opposite reverb return")
    inserted = phrase(64, 0, "wait 580")
    if capture(inserted, 0) != capture(inserted, 127):
        raise ValueError("Part pan changed Waterphn's stereo insert")
    delay = dry.replace("5E 00", "5E 7F")
    if sample_span(capture(delay, 0), 480, 650) == sample_span(capture(delay, 64), 480, 650):
        raise ValueError("Part pan did not change Mad Tube's system delay input")
    print("Verified independent reverb returns, pan on the system delay send, and Waterphn's stereo insert.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="Local VL70-m reverse engineering checkout")
    parser.add_argument("--simulator", type=Path, help="FM-1 panel simulator with reverb and Delay L/R")
    parser.add_argument("--dry-simulator", type=Path, help="FM-1 panel simulator built without effects")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="fmpm-pan-") as folder:
        directory = Path(folder)
        check_controller(args.research, directory)
        if args.simulator:
            check_output(args.simulator.resolve(), directory, effects=True)
        if args.dry_simulator:
            check_output(args.dry_simulator.resolve(), directory, effects=False)


if __name__ == "__main__":
    main()

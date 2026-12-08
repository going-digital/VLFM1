#!/usr/bin/env python3
"""Verify the VL70-m post-insert volume and expression faders."""

import argparse
from pathlib import Path
import tempfile

from capture_factory_delay import attenuation_gain
from capture_factory_reverb import capture_class
from check_fm1_delay import sample_span
from check_fm1_reverb import record
from check_nrpn import CHANGE, PART, compile_controller, execute
from check_reverb_layout import patch_settings


VOLUMES = 0xC6470


def check_native(research, directory):
    rom = (research / "vl70m_swapped.bin").read_bytes()
    part, effects = next(patch_settings(rom))
    analysis = research / "analysis"
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    image = bytearray(rom)
    image[0x20FC4:0x20FC6] = b"\x54\x70"  # Suppress outbound part notifications.
    capture = capture_class(analysis)
    controller = compile_controller(directory)
    cpu = capture(bytes(image), ram, effects)

    for cc, gate in ((7, 0x32), (11, 0x34)):
        for receive in (0, 1):
            part[gate] = receive
            controller.reset(bytes(part))
            cpu.write(0x205349 + cc, 0, 1)
            for offset, value in enumerate(part):
                cpu.write(PART + offset, value, 1)
            for value in range(128):
                cpu.write(0x20E911, cc, 1)
                cpu.write(0x20E912, value, 1)
                execute(cpu, CHANGE)
                controller.change(cc, value)
                if controller.read_source(cc) != cpu.read(0x205349 + cc, 1):
                    raise ValueError(f"Receive gate {receive}, CC{cc} value {value} differs from H8")
                if controller.read_part(0x0B) != cpu.read(PART + 0x0B, 1):
                    raise ValueError(f"Part volume after CC{cc} value {value} differs from H8")

    count = 0
    cpu.write(0x205327, 0, 1)  # Use the hardware breath source.
    for receive in (0, 1):
        part[0x34] = receive
        cpu.write(PART + 0x34, receive, 1)
        controller.reset(bytes(part))
        for expression_mode in (0, 1):
            cpu.write(0x204DB6, expression_mode, 1)
            mirror = controller.expression_is_breath(expression_mode)
            for value in range(128):
                cpu.write(0x20534B, 0x7F - value, 1)
                cpu.write(0x20E911, 11, 1)
                cpu.write(0x20E912, value, 1)
                execute(cpu, CHANGE)
                expected = value if mirror else 0x7F - value
                if cpu.read(0x20534B, 1) != expected:
                    raise ValueError(f"Unexpected native CC11 breath routing at mode {expression_mode}, value {value}")
    print("Matched native CC11 breath routing for all 512 expression mode, receive gate and value cases.")
    for expression_mode in (0, 1):
        cpu.write(0x204DB6, expression_mode, 1)
        cpu.write(0x205327, 0, 1)
        cpu.write(0x20531B, 127, 1)
        for value in range(128):
            for volume, expression in ((value, 64), (100, value)):
                cpu.write(PART + 0x0B, volume, 1)
                cpu.write(PART + 0x0E, 64, 1)
                cpu.write(0x205354, expression, 1)
                cpu.r[4] = PART
                execute(cpu, 0x16720)
                code = rom[VOLUMES + volume] + (rom[VOLUMES + expression] if expression_mode else 0)
                expected = min(code, 255)
                if cpu.r[3] & 255 != expected or cpu.r[1] & 0xFFFF != min(expected + 8, 255) * 257:
                    raise ValueError(f"Unexpected native attenuation for volume {volume}, expression {expression}")
                count += 1
    print(f"Matched 512 H8 CC updates and {count} native post-insert fader setups.")
    return rom[VOLUMES:VOLUMES + 128]


def phrase(program, command):
    return f"""wait 40
midi TRS C0 {program - 1:02X} 00
midi TRS B0 5B 00
midi TRS B0 5E 00
midi TRS B0 02 70
wait 40
wav wind.wav
midi TRS 90 3C 60
wait 340
{command}
wait 180
midi TRS 80 3C 00
wait 120
wavstop
expect engine_failed 0
"""


def check_audio(host, directory, volume_codes, effects):
    for program in ((19, 64) if effects else (19,)):
        for cc, original in ((7, 100), (11, 127)):
            base = record(host, directory, "base", phrase(program, f"midi TRS B0 {cc:02X} {original:02X}"))
            if max(abs(value) for frame in sample_span(base, 370, 480) for value in frame) < 30:
                raise ValueError(f"Program {program} produced insufficient audio for a gain comparison")
            for value in (64, 0):
                fader = record(host, directory, "fader", phrase(program, f"midi TRS B0 {cc:02X} {value:02X}"))
                if sample_span(fader, 70, 250) != sample_span(base, 70, 250):
                    raise ValueError("A fader event changed audio before it arrived")
                gain = attenuation_gain(volume_codes[value]) / attenuation_gain(volume_codes[original])
                expected = sample_span(base, 370, 480)
                got = sample_span(fader, 370, 480)
                if any(abs(actual - source * gain) > 2.0
                       for a, b in zip(got, expected) for actual, source in zip(a, b)):
                    raise ValueError(f"Program {program} CC{cc} {value} did not follow the native fader curve")
    print("Verified held-note CC7 and CC11 with " + ("mono and stereo inserts." if effects else "effects disabled."))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path)
    parser.add_argument("--simulator", type=Path, help="FM-1 panel simulator with Amp Simulator and Delay L/R")
    parser.add_argument("--dry-simulator", type=Path, help="FM-1 panel simulator built without effects")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="fmpm-insert-fader-") as folder:
        directory = Path(folder)
        codes = check_native(args.research, directory)
        if args.simulator:
            check_audio(args.simulator.resolve(), directory, codes, effects=True)
        if args.dry_simulator:
            check_audio(args.dry_simulator.resolve(), directory, codes, effects=False)


if __name__ == "__main__":
    main()

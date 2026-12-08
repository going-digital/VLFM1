#!/usr/bin/env python3
"""Compare wind controller receive switches against the VL70-m H8 dispatcher."""

import argparse
from pathlib import Path
from tempfile import TemporaryDirectory

from capture_factory_reverb import capture_class
from check_nrpn import PART, compile_controller, execute
from check_reverb_layout import patch_settings


DISPATCH = 0x1B50C
MESSAGE = 0x20F700
SOURCES = 0x205349
NOTE_RX = 0x2E
PROGRAM_RX = 0x2B
BANK_RX = 0x39


def verify_note_and_bank_dispatch(capture, image, part, effects, controller):
    image = bytearray(image)
    # Skip the note engine after the dispatcher copies the incoming message.
    for entry in (0xCC606, 0xCC60E):
        image[entry:entry + 4] = (0x1B726).to_bytes(4, "big")
    # Record the program passed to the part setter, leaving the dispatcher intact.
    request = 0x20F7F0
    image[0x1BC18:0x1BC20] = b"\x6a\xa8" + request.to_bytes(4, "big") + b"\x54\x70"
    cpu = capture(bytes(image), b"", effects)

    def dispatch(status, first, second):
        for offset, byte in enumerate((status, first, second)):
            cpu.write(MESSAGE + offset, byte, 1)
        cpu.r[4], cpu.r[5], cpu.r[6] = 0x205317, 2, MESSAGE
        execute(cpu, DISPATCH)

    count = 0
    for enabled in (0, 1):
        for global_cc in (0, 1):
            for slot in (NOTE_RX, PROGRAM_RX, BANK_RX):
                selected = bytearray(part)
                selected[0x2C] = global_cc
                selected[slot] = enabled
                controller.reset(bytes(selected))
                for index, byte in enumerate(selected):
                    cpu.write(PART + index, byte, 1)
                for value in range(128):
                    if slot == NOTE_RX:
                        for status, velocity in ((0x90, 96), (0x80, 64), (0x90, 96), (0x90, 0)):
                            cpu.write(0x20E910, 0, 1)
                            dispatch(status, value, velocity)
                            controller.message(status, value, velocity)
                            expected = value if enabled and status == 0x90 and velocity != 0 else 128
                            if cpu.read(0x20E910, 1) != status * enabled or controller.active_note() != expected:
                                raise ValueError(f"Note receive switch differs for {status:02x} {value} {velocity}")
                            count += 1
                    elif slot == PROGRAM_RX:
                        cpu.write(request, 255, 1)
                        dispatch(0xC0, value, 0)
                        if cpu.read(request, 1) != (value if enabled else 255) or controller.program_requested(value) != enabled:
                            raise ValueError(f"Program Change receive switch differs for program {value}")
                        count += 1
                    else:
                        for cc in (0, 32):
                            previous = cpu.read(SOURCES + cc, 1)
                            dispatch(0xB0, cc, value)
                            controller.message(0xB0, cc, value)
                            expected = value if global_cc and enabled else previous
                            if cpu.read(SOURCES + cc, 1) != expected or controller.read_source(cc) != expected:
                                raise ValueError(f"Bank Select receive switch differs for CC{cc} {value}")
                            count += 1
    print(f"Matched the H8 Note, Program Change and Bank Select receive switches in {count:,} cases.")


def verify_note_limits(capture, rom, part, effects, controller):
    cpu = capture(rom, b"", effects)
    selected = bytearray(part)
    count = 0
    for low, high in ((0, 127), (0, 0), (127, 127), (48, 84), (72, 72), (84, 48)):
        selected[0x0F:0x11] = bytes((low, high))
        cpu.write(PART + 0x0F, low, 1)
        cpu.write(PART + 0x10, high, 1)
        selected[8] = 88  # The test key is the MIDI key before part transposition.
        for key in range(128):
            cpu.setbyte(8, key)
            execute(cpu, 0x20A74)
            expected = key if (cpu.r[0] & 0xffff) == 0 else 128
            for status, velocity in ((0x80, 64), (0x90, 0)):
                controller.reset(bytes(selected))
                controller.message(0x90, key, 96)
                if controller.active_note() != expected:
                    raise ValueError(f"Note {key} outside H8 behavior for limits {low}..{high}")
                controller.message(status, key, velocity)
                if controller.active_note() != 128:
                    raise ValueError(f"Note {key} remained active after release")
                count += 1

    selected[0x0F:0x11] = bytes((48, 84))
    controller.reset(bytes(selected))
    controller.message(0x90, 60, 96)
    controller.message(0x90, 85, 96)
    if controller.active_note() != 60:
        raise ValueError("Rejected Note On interrupted a held note")
    controller.message(0x80, 60, 64)
    if controller.active_note() != 128:
        raise ValueError("Rejected Note On was retained for note-off fallback")
    controller.play(85, 96, 1)
    if controller.active_note() != 85:
        raise ValueError("MIDI note limits affected the local keyboard audition")
    print(f"Matched the H8 MIDI note limits and verified both release encodings in {count:,} cases.")


def verify(research):
    analysis = research / "analysis"
    rom = (research / "vl70m_swapped.bin").read_bytes()
    settings = list(patch_settings(rom))
    part, effects = settings[0]
    image = bytearray(rom)
    # Start after the transport selection and return before the original
    # frame's epilogue. Omit MIDI thru and the panel-notification routines.
    for entry in (0x1B726, 0x1B79E, 0x1B7CC, 0x4E9A):
        image[entry:entry + 2] = b"\x54\x70"
    capture = capture_class(analysis)
    cpu = capture(bytes(image), b"", effects)
    count = 0
    switches = (0x29, 0x2A, 0x31, 0x37)
    with TemporaryDirectory(prefix="fmpm-midi-receivers-") as tmp:
        controller = compile_controller(Path(tmp))
        for global_cc in (0, 1):
            for disabled in ((), switches, *((slot,) for slot in switches)):
                selected = bytearray(part)
                selected[0x2C] = global_cc
                for slot in disabled:
                    selected[slot] = 0
                controller.reset(bytes(selected))
                for index, value in enumerate(selected):
                    cpu.write(PART + index, value, 1)
                for index in (1, 2, 4, 16, 66, 96, 98, 99):
                    cpu.write(SOURCES + index, 0, 1)

                def compare(status, first, second, indices, accepted):
                    nonlocal count
                    for offset, value in enumerate((status, first, second)):
                        cpu.write(MESSAGE + offset, value, 1)
                    cpu.r[4], cpu.r[5], cpu.r[6] = 0x205317, 2, MESSAGE
                    execute(cpu, DISPATCH)
                    if bool(controller.message(status, first, second)) != accepted:
                        raise ValueError(f"Unexpected C dispatch for {status:02x} {first} {second}")
                    for index in indices:
                        if cpu.read(SOURCES + index, 1) != controller.read_source(index):
                            raise ValueError(f"H8 source {index} differs for {status:02x} {first} {second}")
                    count += 1

                for cc in (1, 2, 4, 16, 66):
                    gate = {1: 0x31, 66: 0x37}.get(cc)
                    accepted = bool(global_cc and gate not in disabled)
                    for value in range(128):
                        compare(0xB0, cc, value, (cc,), accepted)
                for value in range(128):
                    compare(0xD0, value, 0, (96,), 0x2A not in disabled)
                    for lsb in (0, 1, 63, 127):
                        compare(0xE0, lsb, value, (98, 99), 0x29 not in disabled)
        verify_note_and_bank_dispatch(capture, image, part, effects, controller)
        verify_note_limits(capture, rom, part, effects, controller)
    print(f"Matched the original H8 MIDI receiver and source writes in {count:,} cases.")
    for offset in (*switches, 0x2C, NOTE_RX, PROGRAM_RX, BANK_RX):
        if any(preset[offset] != 1 for preset, _ in settings):
            raise ValueError(f"Expected factory receiver {offset:02x} to be enabled on all 256 patches")
    print("Verified the enabled defaults across both factory banks.")
    if any(preset[0x0F:0x11] != bytes((0, 127)) for preset, _ in settings):
        raise ValueError("Expected the full MIDI note range on all 256 factory patches")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="Local VL70-m reverse engineering checkout")
    args = parser.parse_args()
    verify(args.research)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Compare Yamaha controller SysEx edits with the original H8 receiver."""

import argparse
from pathlib import Path
from tempfile import TemporaryDirectory

from capture_factory_reverb import capture_class
from check_nrpn import PART, compile_controller, execute
from check_reverb_layout import patch_settings

ELEMENT = 0x204DAC
ELEMENT_CONTROL_BYTES = 0x3D
MISC = 0x204D80
MISC_CONTROLS = range(3, 0x1B)


def verify(research, controller):
    rom = bytearray((research / "vl70m_swapped.bin").read_bytes())
    part, effects = next(patch_settings(rom))
    # Keep the receive parser and Common Part writers. Skip display and hardware callbacks.
    for entry in (0x1841A, 0x21F3C, 0x21F72, 0x5F22, 0x542A, 0x20DBC, 0x20D84):
        rom[entry:entry + 2] = b"\x54\x70"

    class Capture(capture_class(research / "analysis")):
        def extend_opcode(self, pc):
            if pc == 0x45F52:  # ADDS #1, ER1
                self.r[1] = (self.r[1] + 1) & 0xFFFFFFFF
            elif pc == 0x45F54:  # DEC.L #1, ER2
                carry = self.c
                self.r[2] = self.addsub(self.r[2], 1, 32, sub=True)
                self.c = carry
            elif self.rom[pc:pc + 4] == b"\x7d\x00\x72\x10":  # BCLR #1, @ER0
                at = self.r[0] & 0xFFFFFF
                self.write(at, self.read(at, 1) & ~2, 1)
                self.pc = pc + 4
                return True
            else:
                return super().extend_opcode(pc)
            self.pc = pc + 2
            return True

    # The running firmware initializes the native element parameter class table.
    ram = (research / "analysis/research/meg/density_recovery/case_0.ram").read_bytes()
    cpu = Capture(bytes(rom), ram, effects)
    cpu.write(0x205330, 1, 1)
    for offset, value in enumerate(part):
        cpu.write(PART + offset, value, 1)
    for offset in range(ELEMENT_CONTROL_BYTES):
        cpu.write(ELEMENT + offset, 0, 1)
    for offset in MISC_CONTROLS:
        cpu.write(MISC + offset, 0, 1)
    controller.reset(bytes(part))
    edit_targets = {
        0x08: (PART, range(len(part)), controller.read_part),
        0x09: (MISC, MISC_CONTROLS, controller.read_misc),
        0x20: (ELEMENT, range(ELEMENT_CONTROL_BYTES), controller.read_element),
    }

    def edit(group, address, *values):
        return bytes((0xF0, 0x43, 0x10, 0x57, group, 0, address, *values, 0xF7))

    def compare(group, address, *values):
        frame = edit(group, address, *values)
        for byte in frame:
            cpu.r[0], cpu.r[1] = 2, byte
            execute(cpu, 0x189F0)
        if not controller.voice_edit(frame, len(frame)):
            raise ValueError(f"C receiver rejected edit {frame.hex()}")
        memory, offsets, read = edit_targets[group]
        for offset in offsets:
            actual = read(offset)
            native = cpu.read(memory + offset, 1)
            if actual != native:
                raise ValueError(f"Edit {frame.hex()}, byte {offset:02x}: C {actual}, H8 {native}")

    offsets = (0x08, 0x0C, 0x0D, 0x0F, 0x10, *range(0x15, 0x22), *range(0x23, 0x28),
               *range(0x41, 0x52), *range(0x59, 0x5F), *range(0x67, 0x6D), *range(0x70, 0x74))
    for address in offsets:
        for value in range(128):
            compare(8, address, value)
    for address, value in ((0x23, 80), (0x70, 55), (0x23, 80), (0x70, 55), (0x23, 81)):
        compare(8, address, value)
    for address, value in ((0x10, 66), (0x0F, 90), (0x10, 23)):
        compare(8, address, value)
    for high in range(16):
        for low in range(16):
            compare(8, 0x09, high, low)
    compare(8, 0x09, 17, 31)
    compare(8, 0x09, 127, 127)
    print(f"Matched {128 * len(offsets) + 258:,} H8 Common Part edit cases and the range crossing sequences.")

    for address in MISC_CONTROLS:
        for value in range(128):
            compare(9, address, value)
    before = bytes(controller.read_misc(i) for i in MISC_CONTROLS)
    cpu.write(0x20E912, 0, 1)
    execute(cpu, 0x20B0A)
    controller.change(121, 0)
    if (before != bytes(controller.read_misc(i) for i in MISC_CONTROLS) or
            before != bytes(cpu.read(MISC + i, 1) for i in MISC_CONTROLS)):
        raise ValueError("Reset All Controllers changed the Common Misc edits")
    print("Matched 3,072 H8 Common Misc edits and verified that CC121 preserves them.")

    sources = (0x0B, 0x0F, 0x13, 0x17, 0x1D, 0x21, 0x25, 0x29, 0x2D, 0x31, 0x35, 0x39)
    depth = (*(source + 1 for source in sources), 0x1A)
    curves = tuple(source + 3 for source in sources if source != 0x17)
    for address in (*sources, *curves, 0x1C):
        for value in range(128):
            compare(0x20, address, value)
    for address in depth:
        for high in (0, 1):
            for low in range(128):
                compare(0x20, address, high, low)
        compare(0x20, address, 64, 55)
        compare(0x20, address, 127, 127)
    print("Matched 6,426 H8 Element edits for the controller sources, depths, curves and embouchure mode.")

    valid = edit(8, 0x1D, 65)
    before = bytes(controller.read_part(i) for i in range(len(part)))
    misc_before = bytes(controller.read_misc(i) for i in MISC_CONTROLS)
    element_before = bytes(controller.read_element(i) for i in range(ELEMENT_CONTROL_BYTES))
    rejected = (valid[:-1], valid[:-1] + b"\x01\xf7", edit(8, 0x22, 1), edit(8, 0x1D, 128),
                valid[:2] + b"\x11" + valid[3:], valid[:3] + b"\x4c" + valid[4:],
                valid[:5] + b"\x01" + valid[6:], edit(8, 0x09, 8), edit(8, 0x0A, 0),
                edit(8, 0x09, 8, 128),
                edit(0x20, 0x18, 1), edit(0x20, 0x18, 1, 128), edit(0x20, 0x19, 1),
                edit(0x20, 0x17, 1, 2), edit(0x20, 0x3D, 1),
                edit(9, 0x02, 1), edit(9, 0x1B, 1), edit(9, 0x17, 1, 2))
    for invalid in rejected:
        if controller.voice_edit(invalid, len(invalid)):
            raise ValueError(f"C receiver accepted {invalid.hex()}")
    if before != bytes(controller.read_part(i) for i in range(len(part))):
        raise ValueError("Rejected frames changed the Common Part")
    if misc_before != bytes(controller.read_misc(i) for i in MISC_CONTROLS):
        raise ValueError("Rejected frames changed the Common Misc controls")
    if element_before != bytes(controller.read_element(i) for i in range(ELEMENT_CONTROL_BYTES)):
        raise ValueError("Rejected frames changed Element controls")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="Local VL70-m reverse engineering checkout")
    args = parser.parse_args()
    with TemporaryDirectory(prefix="fmpm-voice-edit-") as tmp:
        verify(args.research, compile_controller(Path(tmp)))


if __name__ == "__main__":
    main()

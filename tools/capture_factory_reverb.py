#!/usr/bin/env python3
"""Capture factory reverb banks by executing the original Yamaha H8 routines."""

import argparse
from collections import Counter
from importlib.util import module_from_spec, spec_from_file_location
import json
from pathlib import Path
from struct import pack

from check_reverb_layout import bank_records, patch_settings, smallest_equivalent_ring


WORK_RAM = 0x200000
EFFECTS = 0x205410
MEG = 0x600000
MEG_STATUS = MEG + 2
UPDATE_EFFECTS = 0x14FA4
UPDATE_DONE = 0x14FEA


class MegCapture:
    """MEG register tap and the extra instructions needed by this ROM path."""

    def __init__(self, rom, ram, effects):
        super().__init__(rom, UPDATE_EFFECTS, dict(enumerate(ram, WORK_RAM)))
        self.r[7] = 0x20F900
        self.writes = {}
        self.pending = {}
        self.index = 0
        for offset, value in enumerate(effects):
            self.write(EFFECTS + offset, value, 1)

    def read(self, address, size):
        if address == MEG_STATUS and size == 1:
            return 0  # MEG ready, as in the original coefficient captures.
        return super().read(address, size)

    def write(self, address, value, size):
        super().write(address, value, size)
        if not MEG <= address < MEG + 32:
            return
        if size == 2:
            self.record(address - MEG, (value >> 8) & 255)
            self.record(address - MEG + 1, value & 255)
        elif size == 1:
            self.record(address - MEG, value & 255)
        else:
            raise ValueError(f"Unexpected MEG write width {size}")

    def record(self, port, value):
        if port == 0:
            self.index = value
            return
        if port in (12, 18):
            self.pending[port] = value
            return
        if port in (13, 19):
            port -= 1
            value |= self.pending.pop(port) << 8
        self.writes[port, self.index] = value

    def extend_opcode(self, pc):
        code = self.rom[pc:pc + 8]
        opcode, operand = code[:2]
        mode, register = operand >> 4, operand & 15
        next_pc = pc + 2

        if code[:2] == b"\0\0":  # NOP
            pass
        elif code[:2] == b"\x04\x01":  # ORC #1,CCR
            self.c = True
        elif opcode == 0x0A and mode == 0:  # INC.B
            carry = self.c
            self.setbyte(register, self.addsub(self.byte(register), 1, 8))
            self.c = carry
        elif opcode in (0x6C, 0x6D) and mode < 8:  # MOV.B/W @ERn+
            width = opcode - 0x6B
            value = self.read(self.r[mode] & 0xFFFFFF, width)
            self.r[mode] = (self.r[mode] + width) & 0xFFFFFFFF
            set_register = self.setbyte if width == 1 else self.setword
            set_register(register, value)
            self.flags(value, 8 * width)
        elif opcode == 0x78 and code[2] == 0x6B and code[3] >> 4 == 10:  # MOV.W indexed store
            address = (self.r[mode] + int.from_bytes(code[4:8], "big")) & 0xFFFFFF
            value = self.word(code[3] & 15)
            self.write(address, value, 2)
            self.flags(value, 16)
            next_pc = pc + 8
        elif code[:3] == b"\x01\x00\x6d" and code[3] < 128:  # MOV.L @ERn+
            address_register = code[3] >> 4
            value = self.read(self.r[address_register] & 0xFFFFFF, 4)
            self.r[address_register] = (self.r[address_register] + 4) & 0xFFFFFFFF
            self.r[code[3] & 7] = value
            self.flags(value, 32)
            next_pc = pc + 4
        elif opcode == 0x13 and mode in (1, 3, 11):  # ROTXR.W/L and ROTR.L
            width = 16 if mode == 1 else 32
            value = self.word(register) if width == 16 else self.r[register]
            bit = (value & 1) if mode == 11 else int(self.c)
            rotated = (value >> 1) | (bit << (width - 1))
            if width == 16:
                self.setword(register, rotated)
            else:
                self.r[register] = rotated
            self.flags(rotated, width)
            self.c = bool(value & 1)
        elif opcode == 0x12 and mode == 11:  # ROTL.L
            value = self.r[register]
            rotated = ((value << 1) | (value >> 31)) & 0xFFFFFFFF
            self.r[register] = rotated
            self.flags(rotated, 32)
            self.c = bool(value >> 31)
        elif opcode == 0x10 and mode == 0:  # SHLL.B
            value = self.byte(register)
            self.setbyte(register, value << 1)
            self.flags(value << 1, 8)
            self.c = bool(value & 128)
        elif opcode == 0x11 and mode == 8:  # SHAR.B
            value = self.byte(register)
            shifted = (value >> 1) | (value & 128)
            self.setbyte(register, shifted)
            self.flags(shifted, 8)
            self.c = bool(value & 1)
        elif opcode in (0x14, 0x15, 0x16):  # OR.B, XOR.B, AND.B
            left, right = self.byte(mode), self.byte(register)
            value = (left | right, left ^ right, left & right)[opcode - 0x14]
            self.setbyte(register, value)
            self.flags(value, 8)
        elif opcode == 0x65 or (opcode == 0x79 and mode == 5):  # XOR.W
            operand_word = self.word(mode) if opcode == 0x65 else int.from_bytes(code[2:4], "big")
            value = self.word(register) ^ operand_word
            self.setword(register, value)
            self.flags(value, 16)
            if opcode == 0x79:
                next_pc = pc + 4
        elif 0xC0 <= opcode <= 0xCF:  # OR.B immediate
            value = self.byte(opcode & 15) | operand
            self.setbyte(opcode & 15, value)
            self.flags(value, 8)
        elif 0x90 <= opcode <= 0x9F or opcode == 0x0E:  # ADDX.B
            destination = register if opcode == 0x0E else opcode & 15
            addend = self.byte(mode) if opcode == 0x0E else operand
            zero = self.z
            value = self.addsub(self.byte(destination), addend + int(self.c), 8)
            self.setbyte(destination, value)
            self.z = self.z and zero
        elif opcode == 0x1B and mode in (7, 15):  # DEC.L
            carry = self.c
            self.r[register] = self.addsub(self.r[register], 2 if mode == 15 else 1, 32, True)
            self.c = carry
        else:
            return False

        self.pc = next_pc
        return True

    def execute(self):
        # A missing instruction aborts this bank unless explicitly implemented
        # above. Bounded execution also catches unexpected device waits.
        for _ in range(20_000):
            try:
                self.run(limit=500_000, stop_at=UPDATE_DONE)
                if self.pc != UPDATE_DONE:
                    raise ValueError(f"Unexpected reverb setup exit at {self.pc:06x}")
                break
            except ValueError as error:
                pc, _, reason = str(error).partition(": ")
                if not reason.startswith("unsupported") or not self.extend_opcode(int(pc, 16)):
                    raise
        else:
            raise ValueError("Too many H8 extension instructions during reverb setup")

    def capture_reverb(self, density):
        self.execute()
        masks = (0x00, 0x28, 0x3C, 0x3E, 0x3F)
        coefficients = [self.writes[12, word] for word in range(0xA0, 0x100)]
        offsets = [self.writes[18, word] for word in range(0x50, 0x80)]
        return pack("<BBH96H48HBB2x", density, masks[density], self.read(0x20A8AE, 1),
                    *coefficients, *offsets, self.writes[9, 0x4E], self.writes[9, 0x5F])


def capture_class(analysis):
    spec = spec_from_file_location("h8_coeff_probe", analysis / "scripts" / "h8_coeff_probe.py")
    probe = module_from_spec(spec)
    spec.loader.exec_module(probe)

    class Capture(MegCapture, probe.Probe):
        pass

    return Capture


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="Local VL70-m reverse engineering checkout")
    parser.add_argument("output", type=Path, help="Destination DENSITY2 bank in factory patch order")
    args = parser.parse_args()

    analysis = args.research / "analysis"
    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    settings = list(patch_settings(rom))  # Also verifies the ROM revision.
    captured = analysis / "research" / "meg" / "density_recovery"
    ram = (captured / "case_0.ram").read_bytes()
    if len(ram) != 65_536:
        parser.error("Expected a 64 KiB H8 work RAM capture")
    capture = capture_class(analysis)
    cases = json.loads((captured / "cases.json").read_text())
    known = bank_records(analysis / "standalone" / "vl_zig" / "effects" / "native_reverb.bin", b"DENSITY2")
    if len(cases) != len(known):
        parser.error("Captured case list and reference bank count differ")
    for index, (case, expected) in enumerate(zip(cases, known)):
        if capture(rom, ram, case["effects"]).capture_reverb(case["density"]) != expected:
            parser.error(f"H8 execution differs from captured reference bank {index}")
    print(f"Verified all {len(known)} existing reverb captures.", flush=True)

    records = []
    for index, (_, effects) in enumerate(settings):
        try:
            records.append(capture(rom, ram, effects).capture_reverb(effects[15]))
        except (ValueError, KeyError, IndexError, RuntimeError) as error:
            parser.error(f"Factory bank {index // 128 + 1}, program {index % 128 + 1}: {error}")

    sizes = Counter(smallest_equivalent_ring(record) for record in records)
    args.output.write_bytes(pack("<8sI", b"DENSITY2", len(records)) + b"".join(records))
    print(f"Captured {len(records)} factory records ({len(set(records))} unique) to {args.output}")
    for size, count in sorted(sizes.items()):
        print(f"{count} factory records are equivalent with a {size:,}-sample ring.")


if __name__ == "__main__":
    main()

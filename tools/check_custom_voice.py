#!/usr/bin/env python3
"""Compare Custom SysEx import with the original H8 receiver and C audio."""

import argparse
import ctypes.util
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
import wave

from capture_factory_reverb import capture_class
from check_nrpn import execute
from import_custom_voice import BLOCK_SIZES, custom_voice
from pack_factory import PATCH_BYTES, factory_records, pack, preset_tables, synth_tables


def bulk_frame(region, slot, payload, device=0):
    count = len(payload)
    body = bytes((count // 128, count % 128, region, 0, slot)) + payload
    return bytes((0xF0, 0x43, device, 0x57)) + body + bytes((-sum(body) & 127, 0xF7))


def verify_h8(analysis, rom, dumps):
    class Capture(capture_class(analysis)):
        def extend_opcode(self, pc):
            if self.rom[pc:pc + 2] == b"\x17\x88":  # NEG.B R0L, bulk checksum
                value = self.addsub(0, self.byte(8), 8, sub=True)
                self.setbyte(8, value)
                self.pc = pc + 2
                return True
            if self.rom[pc:pc + 4] == b"\x7d\x00\x72\x10":  # BCLR #1, @ER0
                address = self.r[0] & 0xffffff
                self.write(address, self.read(address, 1) & ~2, 1)
                self.pc = pc + 4
                return True
            return super().extend_opcode(pc)

    image = bytearray(rom)
    # Leave the wire parser, checksum, and Custom RAM writes intact.
    # Omit MIDI thru, EEPROM storage, and display and live-voice notifications.
    for entry in (0x1841A, 0x21F3C, 0x21F72, 0x1F66E, 0x5F22, 0x542A):
        image[entry:entry + 2] = b"\x54\x70"
    cpu = Capture(bytes(image), b"", b"")
    cpu.write(0x205330, 1, 1)
    for slot, stream in enumerate(dumps):
        for position, byte in enumerate(stream):
            cpu.r[0], cpu.r[1] = 2, byte
            execute(cpu, 0x189F0)
            flags = cpu.read(0x20E066, 1)
            if flags:
                raise ValueError(f"H8 rejected byte {position + 1} ({byte:02x}) in Custom slot {slot + 1}: {flags:02x}")
    for slot, stream in enumerate(dumps):
        address = 0x2028C0 + PATCH_BYTES * slot
        native = bytes(cpu.read(address + index, 1) for index in range(PATCH_BYTES))
        if custom_voice(stream) != native:
            raise ValueError(f"Custom slot {slot + 1} differs from the H8 receiver")
    print(f"All {len(dumps)} Custom slots match the original H8 MIDI receiver byte for byte.", flush=True)


def verify_import(dumps, records):
    combined = b"".join(dumps)
    for slot, record in enumerate(records):
        if custom_voice(combined, slot=slot) != record:
            raise ValueError(f"Could not extract Custom slot {slot + 1} from the full dump")
    first = dumps[0]
    common_frame = first[:BLOCK_SIZES[0x30] + 11]
    element_frame = first[len(common_frame):]
    checksum_error = first[:-2] + bytes((first[-2] ^ 1, 0xF7))
    different_device = bulk_frame(0x31, 0, records[0][BLOCK_SIZES[0x30]:], device=4)
    duplicate_conflict = bulk_frame(0x30, 0, records[1][:BLOCK_SIZES[0x30]])
    wrong_size = bulk_frame(0x30, 0, records[0][:BLOCK_SIZES[0x30] - 1])
    for rejected in (combined, first[:-1], common_frame, checksum_error, common_frame + different_device,
                     first + duplicate_conflict, wrong_size + element_frame):
        try:
            custom_voice(rejected)
        except ValueError:
            continue
        raise ValueError("Imported an ambiguous, incomplete or corrupt dump")
    with_realtime = element_frame[:15] + b"\xf8\xfe" + element_frame[15:]
    if custom_voice(with_realtime + common_frame + common_frame) != records[0]:
        raise ValueError("Could not handle reordered blocks, realtime messages, or an identical repeated block")
    print("Verified slot selection, reordered blocks, realtime data and rejection of invalid dumps.", flush=True)


def verify_audio(research, rom, renderer, library, programs, dumps):
    engine = research / "analysis" / "standalone" / "vl_zig"
    with TemporaryDirectory(prefix="fmpm-custom-audio-") as folder:
        root = Path(folder)
        assets = root / "bank.bin", root / "tables.bin"
        assets[0].write_bytes(pack(rom, library))
        assets[1].write_bytes(synth_tables(rom))
        command = [renderer, *assets, engine / "synthesis_data.bin", engine / "post_data.bin"]
        dump = root / "voice.syx"
        for index, stream in zip(programs, dumps):
            expected, imported = root / "factory.wav", root / "custom.wav"
            boundary = BLOCK_SIZES[0x30] + 11
            # Reverse the block order and interleave realtime MIDI inside the element.
            dump.write_bytes(stream[boundary:boundary + 20] + b"\xf8\xfe" +
                             stream[boundary + 20:] + stream[:boundary])
            bank, program = divmod(index, 128)
            subprocess.run([*command, expected, str(bank + 1), str(program + 1)], check=True)
            subprocess.run([*command, imported, "--sysex", dump], check=True)
            if expected.read_bytes() != imported.read_bytes():
                raise ValueError(f"Imported voice differs from factory bank {bank + 1}, program {program + 1}")
        rejected = root / "rejected.wav"
        first = dumps[0]
        boundary = BLOCK_SIZES[0x30] + 11
        element = first[boundary:]
        corrupt = element[:-2] + bytes((element[-2] ^ 1, 0xF7))
        wrong_device = bytearray(element)
        wrong_device[2] = 1
        overflow = element[:-1] + b"\x00\xf7"
        cases = (first[:boundary], first[:-1], first[:boundary] + corrupt, first[:boundary] + wrong_device,
                 first + dumps[1], first[:boundary] + overflow, first[:-1] + dumps[0])
        for stream in cases:
            dump.write_bytes(stream)
            result = subprocess.run([*command, rejected, "--sysex", dump], capture_output=True)
            if result.returncode != 1 or rejected.exists():
                raise ValueError("The C renderer accepted an incomplete, ambiguous or invalid Custom voice")
    print(f"Imported voices matched all {len(programs)} factory dry recordings sample for sample.", flush=True)
    print(f"The C renderer rejected {len(cases)} malformed or ambiguous dump streams.", flush=True)


def verify_usb_simulator(simulator, rom, records, custom_effects=False):
    size = BLOCK_SIZES[0x30]
    dry_offset = 15 + preset_tables(rom)[152:202].index(0x11)

    def frames(slot, record):
        return (bulk_frame(0x30, slot, record[:size]), bulk_frame(0x31, slot, record[size:]))

    def sysex(frame):
        return f"sysex {frame.hex()}"

    reference = bytearray(records[0])
    reference[dry_offset] = 127
    muted = bytearray(reference)
    muted[dry_offset] = 0
    bank = [reference, muted, *records[2:]]
    lines = ["expect custom_slots 0", "midi TRS B0 00 21", "midi TRS B0 20 02",
             "midi TRS C0 00 00", "wait 40", "expect bank 0"]
    common, element = frames(0, reference)
    corrupt = element[:-2] + bytes((element[-2] ^ 1, 0xF7))
    lines += [sysex(common), "wait 20", "expect custom_slots 0", sysex(corrupt),
              sysex(element), "wait 30", "expect custom_slots 0"]
    # Start slot 1 with its Element block still present from the previous test.
    lines.append(sysex(common))
    lines += ["wait 40", "expect custom_slots 1", "expect custom_save 1",
              "turn SELECT -1", "wait 40", "expect bank 2", "expect program 0",
              "turn PRESET -1", "wait 40", "expect program 0"]
    # Interleave all remaining Common and Element blocks to exercise six-slot assembly.
    pairs = [frames(slot, record) for slot, record in enumerate(bank[1:], 1)]
    lines += [sysex(pair[0]) for pair in reversed(pairs)]
    lines += [sysex(pair[1]) for pair in pairs]
    lines += ["wait 180", "expect custom_slots 63", "expect store_writes 6", "reboot",
              "wait 80", "expect custom_slots 63", "expect bank 0",
              "turn SELECT -1", "wait 40", "expect bank 2", "expect program 0",
              "turn PRESET -1", "wait 40", "expect program 5",
              "turn PRESET 1", "wait 40", "expect program 0",
              "midi TRS B0 00 21", "midi TRS B0 20 02", "midi TRS B0 02 6E"]
    for slot in range(6):
        lines += [f"midi TRS C0 {slot:02X} 00", "wait 20", f"expect program {slot}",
                  "midi TRS B0 5B 00", "midi TRS B0 5D 00", "midi TRS B0 5E 00",
                  f"wav slot-{slot}.wav", "midi TRS 90 3C 60", "wait 250", "expect note 60",
                  "midi TRS 80 3C 00", "wait 50", "wavstop", "expect engine_failed 0"]
    if custom_effects:
        lines += ["midi TRS C0 01 00", "wait 20", "midi TRS B0 5B 7F",
                  "midi TRS B0 5D 00", "midi TRS B0 5E 00"]
        for filename, edits in (("wet", []), ("return-off", ["sysex f043105702010c00f7"]),
                                ("unknown-shape", ["sysex f043105702010c40f7", "sysex f04310570201027ff7"])):
            lines += [*edits, f"wav {filename}.wav", "midi TRS 90 3C 60", "wait 450",
                      "midi TRS 80 3C 00", "wait 190", "wavstop", "midi TRS B0 78 00"]
    # A failed flash replacement must leave the earlier audible record in place.
    lines += ["flash_fail 1", *(sysex(frame) for frame in frames(0, muted)), "wait 70",
              "expect custom_save 2", "expect custom_slots 63", "expect store_writes 6",
              "flash_fail 0", "reboot", "wait 80", "expect custom_slots 63",
              "midi TRS B0 00 21", "midi TRS B0 20 02", "midi TRS C0 00 00",
              "midi TRS B0 02 6E", "wait 20", "wav retained.wav",
              "midi TRS 90 3C 60", "wait 250", "expect note 60", "wavstop", "expect engine_failed 0"]
    with TemporaryDirectory(prefix="fmpm-custom-usb-") as path:
        directory = Path(path)
        script = directory / "custom-usb.txt"
        script.write_text("\n".join(lines) + "\n")
        subprocess.run([simulator, script, directory], check=True)
        for slot, filename in enumerate([f"slot-{i}.wav" for i in range(6)] + ["retained.wav"]):
            with wave.open(str(directory / filename), "rb") as audio:
                data = audio.readframes(audio.getnframes())
            if not data or bool(any(data)) != (slot != 1):
                raise ValueError(f"{filename} did not honor its saved dry level")
        if custom_effects:
            for filename in ("wet", "return-off", "unknown-shape"):
                with wave.open(str(directory / f"{filename}.wav"), "rb") as audio:
                    data = audio.readframes(audio.getnframes())
                stereo = any(data[i:i + 2] != data[i + 2:i + 4] for i in range(0, len(data), 4))
                if not data or bool(any(data)) != (filename == "wet") or stereo != (filename == "wet"):
                    raise ValueError(f"Unexpected output for Custom effect case {filename}")
            print("Verified a wet-only Custom voice, live return mute, and saved-dry fallback for an unknown shape.")
    print("USB imported all six Custom slots. Panel and MIDI recall, saved dry level, reboot and failed replacement passed.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="Local VL70-m reverse engineering checkout")
    parser.add_argument("--renderer", type=Path, help="Compiled tools/render.c")
    parser.add_argument("--simulator", type=Path, help="FM-1 panel simulator built with --host")
    parser.add_argument("--custom-effects", action="store_true", help="Check an opt-in Custom-effects simulator")
    parser.add_argument("--lz4-library", default=ctypes.util.find_library("lz4"))
    args = parser.parse_args()
    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    factory = list(factory_records(rom))
    programs = (0, 13, 39, 66, 132, 236)
    records = [factory[index] for index in programs]
    boundary = BLOCK_SIZES[0x30]
    dumps = [bulk_frame(0x30, slot, record[:boundary]) + bulk_frame(0x31, slot, record[boundary:])
             for slot, record in enumerate(records)]
    verify_import(dumps, records)
    verify_h8(args.research / "analysis", rom, dumps)
    if args.renderer:
        if not args.lz4_library:
            parser.error("--renderer also needs the location of liblz4")
        verify_audio(args.research, rom, args.renderer.resolve(), args.lz4_library, programs, dumps)
    if args.simulator:
        verify_usb_simulator(args.simulator.resolve(), rom, records, args.custom_effects)


if __name__ == "__main__":
    main()

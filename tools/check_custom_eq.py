#!/usr/bin/env python3
"""Verify the Custom mono EQ decoder against equations, H8 uploads and USB playback."""

import argparse
import ctypes as ct
from itertools import product
import os
from pathlib import Path
from random import Random
import subprocess
from tempfile import TemporaryDirectory
import wave

from capture_factory_inserts import EQ_SLOTS
from capture_factory_modulation import live_mixer
from check_nrpn import execute
from capture_factory_reverb import capture_class
from check_custom_voice import bulk_frame, BLOCK_SIZES
from check_reverb_layout import patch_settings
from native_eq_tables import band_words, table_inputs, write_tables
from pack_factory import factory_records, preset_tables


BASELINE = bytes((64, 40, 64, 10, 64, 20, 40))
RANGES = [range(lo, hi + 1) for lo, hi in
          ((52, 76), (14, 54), (52, 76), (10, 120), (52, 76), (4, 40), (28, 58))]
BANDS = (((0, 5), (6, 5, 0, 3, 0)), ((2, 1, 3), (12, 11, 10, 9, 8)),
         ((4, 6), (18, 17, 0, 15, 0)))


def compile_decoder(folder, rom):
    firmware = Path(__file__).resolve().parent.parent / "firmware"
    wrapper, target = folder / "eq.c", folder / "eq.so"
    with wrapper.open("w") as source:
        source.write('#include "insert.h"\n')
        write_tables(source, rom)
        source.write("bool decode(const uint8_t *p, uint16_t *w) {\n"
                     "    return fmpm_native_eq_words(&native_eq_tables, p, w);\n}\n"
                     "bool decode_stereo(const uint8_t *p, uint16_t *w) {\n"
                     "    return fmpm_native_stereo_eq_words(&native_eq_tables, p, w);\n}\n")
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off",
                    "-shared", "-fPIC", "-I", firmware, wrapper, firmware / "native_eq.c",
                    "-o", target], check=True)
    library = ct.CDLL(str(target))
    for decoder in (library.decode, library.decode_stereo):
        decoder.argtypes = [ct.c_char_p, ct.POINTER(ct.c_uint16)]
        decoder.restype = ct.c_bool
    return library


def verify_words(research, rom, decoder):
    tangents, gains = table_inputs(rom)
    words = (ct.c_uint16 * 24)()
    count = 0
    for band, (fields, slots) in enumerate(BANDS):
        params = bytearray(BASELINE)
        for settings in product(*(RANGES[index] for index in fields)):
            for index, value in zip(fields, settings):
                params[index] = value
            gain, freq = settings[:2]
            width = settings[2] if band == 1 else 0
            expected = band_words(tangents[freq], gains[abs(gain - 64)], gain < 64, width, band == 2)
            if not decoder(bytes(params), words) or any(
                (words[slot] != target & 65535) for slot, target in zip(slots, expected) if slot
            ):
                raise ValueError(f"EQ coefficient mismatch in band {band + 1}: {settings}")
            count += 1
    for index, values in enumerate(RANGES):
        for bad in (values.start - 1, values.stop):
            params = bytearray(BASELINE)
            params[index] = bad
            if decoder(bytes(params), words):
                raise ValueError(f"Accepted invalid EQ parameter {index + 1}: {bad}")
    print(f"All {count:,} documented band configurations matched the Yamaha equations.")

    analysis = research / "analysis"
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    capture = capture_class(analysis)
    effects = next(bytearray(effect) for _, effect in patch_settings(rom)
                   if effect[80] == 76 and effect[92] == 0)
    rng = Random(280)
    sweep = [bytes(rng.choice(values) for values in RANGES) for _ in range(128)]
    for field, values in enumerate(RANGES):
        for value in values:
            params = bytearray(BASELINE)
            params[field] = value
            sweep.append(bytes(params))
    sweep.extend(bytes(effect[82:89]) for _, effect in patch_settings(rom)
                 if effect[80] == 76 and effect[92] == 0)
    sweep.extend(bytes(effect[44:57:2]) for _, effect in patch_settings(rom)
                 if effect[41] == 76 and effect[67:69] == b"\0\0")
    for params in sweep:
        effects[82:89] = params
        cpu = capture(rom, ram, effects)
        cpu.execute()
        if not decoder(params, words) or any(
            words[slot - 0x88] != cpu.writes[12, slot] for slot in EQ_SLOTS
        ):
            raise ValueError(f"Native H8 mono EQ upload mismatch: {list(params)}")
    print(f"Matched every used coefficient word in {len(sweep)} H8 uploads.")


def verify_stereo_words(research, rom, decoder):
    analysis = research / "analysis"
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    capture = capture_class(analysis)
    part, stored = next((part, effects) for part, effects in patch_settings(rom) if effects[41:43] == b"\x4d\0")
    offsets = (46, 74, 75, 76, 50, 44, 48)
    slots = (0x0e, 0x0d, 0x0c, 0x15, 0x14, 0x13, 0x12, 0x11, 0x1e, 0x1d, 0x1c)
    words = (ct.c_uint16 * 56)()
    checked = 0
    for mode in (0, 1):
        for offset, values in zip(offsets, RANGES):
            for value in sorted({values.start, stored[offset], values.stop - 1}):
                effects = bytearray(stored)
                effects[67:69] = (mode, 0)
                effects[offset] = value
                cpu = live_mixer(capture, rom, ram, part, effects)
                execute(cpu, 0x5090)
                execute(cpu, 0x536e)
                if not decoder(bytes(effects[k] for k in offsets), words) or any(
                        words[slot] != cpu.writes[12, 0x38 + slot] for slot in slots):
                    raise ValueError(f"Native H8 stereo EQ mismatch at offset {offset}, value {value}, mode {mode}")
                checked += 1
    print(f"Matched all stereo EQ coefficient words in {checked} H8 insert and system uploads.")


def verify_playback(simulator, rom, folder):
    records = list(factory_records(rom))
    settings = list(patch_settings(rom))
    index = next(i for i, (part, effects) in enumerate(settings)
                 if effects[80] == 76 and effects[92] == 0 and part[0x11] == 127
                 and effects[67:69] == b"\0\x7f")
    effect_offsets = preset_tables(rom)[202:300]

    def write_effect(record, offset, value):
        record[65 + effect_offsets.index(offset)] = value

    native = bytearray(records[index])
    variation = native.copy()
    bypass = native.copy()
    write_effect(variation, 80, 64)
    write_effect(bypass, 80, 64)
    write_effect(variation, 41, 76)
    write_effect(variation, 42, 0)
    write_effect(variation, 67, 0)
    write_effect(variation, 68, 0)
    for i, value in enumerate(settings[index][1][82:89]):
        write_effect(variation, 44 + 2 * i, value)
    lines = []
    size = BLOCK_SIZES[0x30]
    for slot, record in enumerate((native, variation, bypass)):
        for region, payload in ((0x30, record[:size]), (0x31, record[size:])):
            lines.append(f"sysex {bulk_frame(region, slot, payload).hex()}")
    lines += ["wait 120", "expect custom_slots 7"]
    for slot in range(4):
        bank, program = divmod(index, 128) if slot == 3 else (2, slot)
        lines += ["reboot", "wait 80", "midi TRS B0 00 21", f"midi TRS B0 20 {bank:02X}",
                  f"midi TRS C0 {program:02X} 00", "wait 30", f"expect bank {bank}",
                  f"expect program {program}", "midi TRS B0 5B 00", "midi TRS B0 5D 00", "midi TRS B0 5E 00",
                  "midi TRS B0 02 6E", "wait 30", f"wav slot{slot}.wav", "midi TRS 90 3C 60",
                  "wait 360", "midi TRS 80 3C 00", "wait 80", "wavstop", "expect engine_failed 0"]
    script = folder / "custom-eq.txt"
    script.write_text("\n".join(lines) + "\n")
    subprocess.run([simulator, script, folder], check=True)
    audio = []
    for slot in range(4):
        with wave.open(str(folder / f"slot{slot}.wav"), "rb") as wav:
            audio.append(wav.readframes(wav.getnframes()))
    if not all(any(record) for record in audio) or audio[0] != audio[1] or audio[0] != audio[3] or audio[0] == audio[2]:
        raise ValueError("Custom insert and Variation EQ must match the factory EQ and change the dry signal")
    print("USB-imported insert and Variation EQ matched the factory dry recording sample for sample.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path)
    parser.add_argument("--simulator", type=Path)
    args = parser.parse_args()
    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    with TemporaryDirectory(prefix="fmpm-custom-eq-") as directory:
        folder = Path(directory)
        library = compile_decoder(folder, rom)
        verify_words(args.research, rom, library.decode)
        verify_stereo_words(args.research, rom, library.decode_stereo)
        if args.simulator:
            verify_playback(args.simulator.resolve(), rom, folder)


if __name__ == "__main__":
    main()

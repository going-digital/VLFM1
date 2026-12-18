#!/usr/bin/env python3
"""Build an FM-1 package using the 256 preset records from a local VL70-m ROM."""

import argparse
import ctypes
import ctypes.util
from hashlib import sha256
import json
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys

from build_fm1 import write_bytes
from fm1_effect_profiles import captured_keys, initializer, values
from pack_factory import BANK_START, PATCH_BYTES, PATCH_COUNT, PATCH_GROUP_SIZES, pack_records, preset_tables


ROM_BYTES = 1 << 20
BANK_END = BANK_START + PATCH_COUNT * PATCH_BYTES
# Fingerprints of the supported CPU-order ROM with and without its preset bank.
STOCK_NONBANK_SHA256 = "93d674ab85fea319dd783a5cf76c270be5f849450f0b8a1d61b86a2107f0c2c0"
STOCK_BANK_SHA256 = "a60f1e9505738c2a3b41bf1bac99a496556ef583b7dcee24d29ce516c9641fa7"
ELEMENT_BYTES = 0x56B


def normalize_rom(data):
    if len(data) != ROM_BYTES:
        raise ValueError(f"Expected a raw {ROM_BYTES:,}-byte VL70-m ROM image")
    swapped = bytearray(data)
    swapped[::2], swapped[1::2] = data[1::2], data[::2]
    for order, image in (("CPU order", data), ("word swapped", bytes(swapped))):
        if sha256(image[:BANK_START] + image[BANK_END:]).hexdigest() == STOCK_NONBANK_SHA256:
            return order, image
    raise ValueError("ROM differs from the supported VL70-m revision outside the two preset banks")


def split_bank(data):
    return [data[i:i + PATCH_BYTES] for i in range(0, len(data), PATCH_BYTES)]


def unpack_bank(data, group_size, library):
    blocks = PATCH_COUNT // group_size
    header_size = 4 * (blocks + 1)
    if len(data) < header_size:
        raise ValueError("Truncated packed preset index")
    offsets = struct.unpack_from(f"<{blocks + 1}I", data)
    if offsets[0] or offsets[-1] != len(data) - header_size:
        raise ValueError("Packed preset index does not fit the configured group size")
    decompress = ctypes.CDLL(library).LZ4_decompress_safe
    decompress.argtypes = ctypes.c_char_p, ctypes.c_void_p, ctypes.c_int, ctypes.c_int
    decompress.restype = ctypes.c_int
    buffer = ctypes.create_string_buffer(group_size * PATCH_BYTES)
    bank = bytearray()
    for start, end in zip(offsets, offsets[1:]):
        if start >= end or end > offsets[-1]:
            raise ValueError("Invalid block range in packed preset index")
        block = data[header_size + start:header_size + end]
        if decompress(block, buffer, len(block), len(buffer)) != len(buffer):
            raise ValueError("Invalid compressed preset block")
        bank.extend(buffer.raw)
    return bytes(bank)


def template_bank(template, library, *, require_stock=True):
    header = (template / "core/patch_bank.h").read_text()
    match = re.search(r"^#define\s+FMPM_PATCH_GROUP_COUNT\s+(\d+)\b", header, re.M)
    group = int(match[1]) if match else 0
    if group not in PATCH_GROUP_SIZES:
        raise ValueError("Cannot determine the template's four- or eight-voice group size")
    packed = bytes(values(initializer(template / "factory_assets.inc", "factory_bank")))
    bank = unpack_bank(packed, group, library)
    if require_stock and sha256(bank).hexdigest() != STOCK_BANK_SHA256:
        raise ValueError("Use a staged FM-1 application with the original VL70-m preset bank as the template")
    return group, packed, split_bank(bank)


def effect_settings(record, effect_map):
    settings = bytearray(104)
    for address, value in zip(effect_map, record[65:163], strict=True):
        settings[address] = value
    return bytes(settings)


def inspect_bank(records, stock, profiles, effect_map):
    if any(effect_settings(record, effect_map) not in profiles for record in stock):
        raise ValueError("The template is missing stock effect profiles. Use a complete effects build")
    presets = []
    for slot, (record, original) in enumerate(zip(records, stock, strict=True)):
        name = record[:8]
        element = record[-ELEMENT_BYTES:]
        effects = effect_settings(record, effect_map)
        problems = []
        if any(not 32 <= character <= 126 for character in name):
            problems.append("Voice name contains characters outside the FM-1 display's ASCII range")
        for address, maximum, field in ((0x2A0, 3, "driver model"), (0x5F, 22, "noise waveform"),
                                        (0x2A1, 5, "noise routing"), (0x2C1, 5, "enhancer routing")):
            if element[address] > maximum:
                problems.append(f"Unsupported {field} value {element[address]}")
        if effects not in profiles:
            blocks = (("Reverb", 0), ("Chorus", 20), ("Variation", 41), ("Distortion", 80))
            types = ", ".join(f"{label} {effects[address]}/{effects[address + 1]}" for label, address in blocks)
            problems.append(f"No capture for this effect configuration ({types})")
        bank, program = divmod(slot, 128)
        presets.append(dict(bank=bank + 1, program=program + 1, name=name.decode("ascii", "replace").rstrip(),
                            changed=record != original, issues=problems))
    return presets


def replace_packed_bank(path, packed):
    source = path.read_text()
    match = re.search(r"\bstatic const uint8_t factory_bank\[\]\s*=\s*\{\n.*?\n\};", source, re.S)
    if match is None:
        raise ValueError("Cannot replace the staged factory bank declaration")
    with path.open("w", encoding="ascii") as output:
        output.write(source[:match.start()] + "static const uint8_t factory_bank[] = {\n")
        write_bytes(output, packed)
        output.write("};" + source[match.end():])


def stage_preset_bank(template, destination, packed, digest):
    destination.mkdir(parents=True)
    # Build output is deliberately excluded. Reuse the platform and generated
    # effects and copy the template's application sources before changing its bank.
    for source in template.iterdir():
        if source.is_file() and not source.name.startswith("."):
            shutil.copy2(source, destination / source.name)
    for name in ("core", "web"):
        source = template / name
        if source.is_dir():
            shutil.copytree(source, destination / name)
    replace_packed_bank(destination / "factory_assets.inc", packed)
    with (destination / "fm1.toml").open("a", encoding="utf-8") as config:
        config.write(f"\n# Converted preset bank SHA-256 {digest}\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom", type=Path, help="Raw modified VL70-m program ROM dump")
    parser.add_argument("--template", required=True, type=Path, help="Staged FM-1 application from a complete stock build")
    parser.add_argument("--inspect", action="store_true", help="Report compatibility without building")
    parser.add_argument("--fm1-base", type=Path, help="Path to the same FM-1 Base platform used by the template")
    parser.add_argument("--sdk", type=Path, help="JieLi AC79 SDK checkout for packaging")
    parser.add_argument("--output", type=Path, help="A new directory for the converted build and preset manifest")
    parser.add_argument("--lz4-library", help="Path to liblz4 if it is outside the system library search")
    args = parser.parse_args()
    if not args.inspect and (args.output is None or args.fm1_base is None):
        parser.error("A build needs --output and --fm1-base. Use --inspect for a compatibility check")
    library = args.lz4_library or ctypes.util.find_library("lz4")
    if not library:
        parser.error("liblz4 was not found. Pass its path with --lz4-library")

    try:
        with args.rom.open("rb") as source:
            order, image = normalize_rom(source.read(ROM_BYTES + 1))
        group, original_packed, stock = template_bank(args.template, library)
        profiles = captured_keys(args.template / "effect_profiles.inc")
        records = split_bank(image[BANK_START:BANK_END])
        presets = inspect_bank(records, stock, profiles, preset_tables(image)[202:300])
        changed = sum(preset["changed"] for preset in presets)
        blocked = [preset for preset in presets if preset["issues"]]
        print(f"{order}: found 256 presets, {changed} different from the stock bank", flush=True)
        for preset in blocked:
            print(f"Preset {preset['bank']}:{preset['program']:03d} {preset['name']}: "
                  + "; ".join(preset["issues"]), file=sys.stderr)
        if blocked:
            parser.exit(1, f"{len(blocked)} presets need additional support before this ROM can be converted.\n")
        if args.inspect:
            print("All 256 presets use effect configurations already supported by the template")
            return 0

        fm1_base = args.fm1_base.resolve()
        builder = fm1_base / "tools/build.py"
        if not builder.is_file():
            raise ValueError(f"Cannot find the FM-1 builder at {builder}")
        destination = args.output.resolve()
        if destination.exists() or destination.is_relative_to(args.template.resolve()):
            raise ValueError("Choose a new output directory outside the template")
        packed = pack_records(records, library, group_size=group)
        if unpack_bank(packed, group, library) != image[BANK_START:BANK_END]:
            raise ValueError("The packed bank did not reproduce every preset byte")
        digest = sha256(image[BANK_START:BANK_END]).hexdigest()
        stage_preset_bank(args.template, destination, packed, digest)
        manifest = dict(rom_sha256=sha256(image).hexdigest(), input_byte_order=order, bank_sha256=digest,
                        group_size=group, packed_bytes=len(packed), stock_packed_bytes=len(original_packed),
                        changed=changed, presets=presets)
        (destination / "rom-conversion.json").write_text(json.dumps(manifest, indent=2) + "\n")
        print(f"Packed bank {len(packed):,} bytes ({len(packed) - len(original_packed):+,} vs stock)", flush=True)
        command = [sys.executable, str(builder), str(destination)]
        if args.sdk:
            command.extend(("--sdk", str(args.sdk.resolve())))
        subprocess.run(command, check=True)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")
    return 0


if __name__ == "__main__":
    sys.exit(main())

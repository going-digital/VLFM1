#!/usr/bin/env python3
"""Build a zero-filled FM-1 ROM-only scaffold using source and the platform SDK."""

import argparse
from hashlib import sha256
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

from build_360 import PROFILE, stage


ROOT = Path(__file__).resolve().parents[1]
BANK_BYTES = 352 * 1024
ASSETS = {
    "factory_bank": f"uint8_t factory_bank[{BANK_BYTES}]",
    "factory_bank_size": "uint32_t factory_bank_size",
    "factory_initial": "uint8_t factory_initial[FMPM_DSP_INIT_BYTES]",
    "factory_post": "uint8_t factory_post[FMPM_DSP_POST_BYTES]",
    "factory_breath_curves": "uint8_t factory_breath_curves[33][128]",
    "factory_wx_expand": "uint8_t factory_wx_expand[128]",
    "factory_pan_gains": "float factory_pan_gains[128]",
    "factory_volume_codes": "uint8_t factory_volume_codes[128]",
    "factory_send_gains": "uint16_t factory_send_gains[128][2]",
    "factory_xg_voices": "struct fmpm_xg_voice factory_xg_voices[62]",
    "factory_tables": "struct rom_synth_tables factory_tables",
    "rom_pressure": "int16_t rom_pressure[0x4000]",
}


def replace(text, before, after):
    if text.count(before) != 1:
        raise ValueError(f"ROM-only stage hook changed: {before}")
    return text.replace(before, after)


def stage_template(platform, output):
    inputs = output.parent / (output.name + "-empty-assets")
    inputs.mkdir(parents=True)
    for name in (PROFILE / "asset-inputs.txt").read_text().splitlines():
        path = inputs / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.touch()
    platform, app = stage(platform, inputs, output)
    declarations = '#include "core/synth.h"\nstruct rom_synth_tables { struct fmpm_synth_tables typed; };\n'
    mixer = ", ".join((2 ** ((8 - code) / 16)).hex() + "f" for code in range(16))
    (app / "factory_assets.inc").write_text(declarations + "".join(
        f"extern const {definition};\n" for definition in ASSETS.values()
    ) + f"static const float factory_mixer_fraction[16] = {{{mixer}}};\n")
    # Definitions compile separately from the code that reads the slots.
    (app / "rom_slots.c").write_text(declarations + "".join(
        f"const {definition} = {{0}};\n" for definition in ASSETS.values()
    ))
    flags = app / "app.h"
    source = re.sub(r"^#define FMPM_(?:FACTORY_\w+|CUSTOM_EFFECTS|DEMO_PLAYBACK) 1\n",
                    "", flags.read_text(), flags=re.M)
    flags.write_text(source.replace('"VL FOR FM-1"', '"VLFM1 ROM"'))
    config = app / "fm1.toml"
    source = replace(config.read_text(), 'o2 = ["core/*.c"]', 'o2 = ["core/*.c", "rom_slots.c"]')
    source = re.sub(r"^app_end = .*", "app_end = 0xB8000", source, flags=re.M)
    source = replace(source, 'cache_ram_ways = 0', 'cache_ram_ways = 7')
    source = replace(source, 'usb_product = "VL for FM-1"', 'usb_product = "VLFM1 ROM"')
    config.write_text(source)
    core = app / "core"
    for name in ("patch_bank.h", "patch_bank.c", "patch_zx0.inc"):
        shutil.copy2(ROOT / "firmware" / name, core / name)
    header = core / "patch_bank.h"
    source = replace(header.read_text(), "#define FMPM_PATCH_BANK_H",
                     "#define FMPM_PATCH_BANK_H\n\n#define FMPM_PATCH_ZX0 1\n"
                     "#define FMPM_WINDLIST_COUNT 37\n#define FMPM_PATCH_GROUP_COUNT 1")
    header.write_text(source)
    # Browser-supplied curve descriptors use the native 6-byte layout.
    (core / "patch_curves.inc").write_text("extern const struct patch_curve patch_curves[69];\n")
    with (app / "rom_slots.c").open("a") as slots:
        slots.write("struct patch_curve { uint16_t first; uint8_t points, lanes, width; };\n"
                    "const struct patch_curve patch_curves[69] = {{0}};\n")
    pressure = core / "dsp" / "pressure_lookup.inc"
    source = pressure.read_text()
    pressure.write_text((ROOT / "profiles/rom-only/pressure.inc").read_text()
                        + source[source.index("static inline dsp_real pressure_from_q15"):])

    # These are the renderer's numeric units. Values are mathematical
    # constants and are independent of the original startup image.
    constants = {
        "ZERO": "0.0f", "HALF": "0.5f", "ONE": "1.0f", "TWO": "2.0f",
        "CLIP_MIN": "-1.0f", "CLIP_MAX": "1.0f - 0x1p-15f",
        "PCM_SCALE": "0x1p15f", "Q16_SCALE": "0x1p16f", "DOUBLE_SCALE": "2.0f",
        "FOUR": "4.0f", "NONLINEAR_SCALE": "16.0f", "Q15_STEP": "0x1p-15f",
        "DELAY_LENGTH": "2048.0f",
    }
    (core / "generated_dsp_constants.inc").write_text("".join(
        f"case CONSTANT_{name}: return float_bits({value});\n" for name, value in constants.items()
    ))
    shutil.copy2(ROOT / "profiles/rom-only/room.inc", app / "rom_room.inc")
    canonical = (ROOT / "fm1" / "app.c").read_text()
    app_source = app / "app.c"
    source = app_source.read_text().replace("#define FMPM_DEMO_PLAYBACK 1\n", "")
    source = replace(source, '#include "factory_assets.inc"', '#include "factory_assets.inc"\n#include "rom_room.inc"')
    source = source.replace("sizeof(factory_bank)", "factory_bank_size")
    cache = "static PLAT_POOL struct fmpm_patch_cache fmpm_patch_scratch;"
    source = replace(source, cache, "enum { FMPM_BANK_STEPS = 12 };\n" + cache)
    before, after = "        int banks = slot_count ? 3 : 2;", "        if (bank == FMPM_CUSTOM_BANK) {"
    canonical_start = canonical.index("#if FMPM_WINDLIST_COUNT")
    canonical_end = canonical.index(after, canonical.index(before, canonical_start))
    at = source.index(before)
    source = source[:at] + canonical[canonical_start:canonical_end] + source[source.index(after, at):]
    source = source.replace("bank_step = select % 6 + enter;", "bank_step = select % 12 + enter;")
    source = source.replace("bank_step + bank_step) % 6;", "bank_step + bank_step) % 12;")
    source = replace(source, "        for (uint32_t j = 0; j < count; ++j, ++i) {\n            fmpm_audio.gain",
                     "        const uint8_t *part = fmpm_voice.performance.preset.part;\n"
                     "        float room_send = (float)part[0x13] * (fader / 127.0f);\n"
                     "        for (uint32_t j = 0; j < count; ++j, ++i) {\n            fmpm_audio.gain")
    source = replace(source, "            float direct = (mono[j] * fader) * fmpm_audio.gain;\n"
                     "            lr[2 * i] = fmpm_audio_word(direct * pan[0]);\n"
                     "            lr[2 * i + 1] = fmpm_audio_word(direct * pan[1]);",
                     "            float left = mono[j] * fader * pan[0];\n"
                     "            float right = mono[j] * fader * pan[1];\n"
                     "            rom_room_sample(mono[j] * room_send, &left, &right);\n"
                     "            lr[2 * i] = fmpm_audio_word(left * fmpm_audio.gain);\n"
                     "            lr[2 * i + 1] = fmpm_audio_word(right * fmpm_audio.gain);")
    app_source.write_text(source)
    return platform, app


def export_template(app, nm, destination):
    build = app / "build"
    # Use llvm-nm with sizes to identify the externally linked, zero-filled
    # assets in XIP. The browser verifies and fills exactly these ranges.
    names = set(ASSETS) | {"patch_curves"}
    symbols = subprocess.check_output([str(nm), "-S", str(build / "fmpm.elf")], text=True)
    slots = {}
    binary = (build / "fmpm.bin").read_bytes()
    for line in symbols.splitlines():
        fields = line.split()
        if len(fields) != 4 or fields[3] not in names:
            continue
        address, size = (int(fields[i], 16) for i in (0, 1))
        offset = address - 0x02000120
        if offset < 0 or not size or offset + size > len(binary) or any(binary[offset:offset + size]):
            raise ValueError(f"Invalid zero-filled XIP slot {fields[3]}")
        slots[fields[3]] = {"offset": address - 0x02000000, "size": size}
    if slots.keys() != names:
        raise ValueError(f"Missing linked asset slots: {sorted(names - slots.keys())}")
    package = (build / "fmpm.fwsc").read_bytes()
    # Strip the package's product ID markers. Only the browser's completed
    # output gets them back, after asset installation and all checksums.
    logical = b"".join(package[i:i + 47] for i in range(0, 960, 48)) + package[960:]
    destination.mkdir(parents=True, exist_ok=True)
    (destination / "template.dat").write_bytes(logical)
    (destination / "layout.json").write_text(json.dumps({
        "templateSha256": sha256(logical).hexdigest(), "slots": dict(sorted(slots.items())),
        "appEnd": 0xB8000, "product": "FM-1_000",
    }, indent=2) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("platform", type=Path)
    parser.add_argument("sdk", type=Path)
    parser.add_argument("nm", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--web", type=Path, default=ROOT / "docs/rom-only")
    args = parser.parse_args()
    platform, app = stage_template(args.platform.resolve(), args.output.resolve())
    subprocess.run([sys.executable, str(platform / "tools/build.py"), str(app), "--sdk", str(args.sdk.resolve())],
                   env=os.environ, check=True)
    export_template(app, args.nm.resolve(), args.web.resolve())


if __name__ == "__main__":
    main()

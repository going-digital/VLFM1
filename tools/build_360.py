#!/usr/bin/env python3
"""Build the full-effects 360 MHz C profile using locally supplied Yamaha assets."""

import argparse
import ctypes.util
import os
from pathlib import Path
import shutil
import subprocess
import sys

from internal_factory import write_internal_asset

ROOT = Path(__file__).resolve().parents[1]
PROFILE = ROOT / "profiles" / "360"


def stage(platform, assets, output, rom=None):
    fields = [Path(name) for name in (PROFILE / "asset-inputs.txt").read_text().splitlines()]
    missing = [assets / name for name in fields if not (assets / name).is_file()]
    if missing:
        raise ValueError("Missing local inputs:\n" + "\n".join(str(path) for path in missing))
    if not (platform / "tools" / "build.py").is_file() or not (platform / "bsp" / "chip").is_dir():
        raise ValueError("Use the pinned fm1-base checkout with its bsp submodule")
    if output.exists():
        raise ValueError(f"Use a new output directory ({output} already exists)")

    local_platform = output / "platform"
    app = output / "app"
    shutil.copytree(platform, local_platform,
                    ignore=shutil.ignore_patterns(".git", "__pycache__", ".venv", ".toolchain", "build"))
    patch = PROFILE / "fm1-base.patch"
    env = os.environ | {"GIT_CEILING_DIRECTORIES": str(local_platform.parent)}
    subprocess.run(["git", "apply", "--check", str(patch)], cwd=local_platform, env=env, check=True)
    subprocess.run(["git", "apply", "--whitespace=nowarn", str(patch)], cwd=local_platform, env=env, check=True)

    app.mkdir()
    shutil.copytree(ROOT / "firmware", app / "core")
    for name in ("app.c", "app.h", "effect_resolver.inc", "delay_parameters.inc", "home_lcd.inc", "home_lcd_font.inc",
                 "home_lcd_font-LICENSE.txt", "panel_lcd.inc", "voice_editor.inc",
                 "controller.h", "controller.inc", "controller_sysex.inc", "controller_menu.inc", "internal_store.inc", "internal_midi.inc"):
        shutil.copy2(ROOT / "fm1" / name, app / name)
    shutil.copytree(PROFILE / "source", app, dirs_exist_ok=True)
    for name in fields:
        target = app / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(assets / name, target)
    if rom is not None:
        from convert_vl70m_rom import normalize_rom

        _, image = normalize_rom(rom.read_bytes())
        write_internal_asset(app / "internal_assets.inc", image)
    return local_platform, app


def compact_stock_bank(app):
    from convert_vl70m_rom import replace_packed_bank, template_bank, unpack_bank
    from pack_factory import pack_records

    library = ctypes.util.find_library("lz4")
    if not library:
        raise ValueError("Install liblz4 to prepare the stock 360 MHz profile")
    group, _, records = template_bank(app, library, require_stock=False)
    if group == 4:
        return
    packed = pack_records(records, library, group_size=4)
    if unpack_bank(packed, 4, library) != b"".join(records):
        raise ValueError("Compacting the factory bank changed its preset data")
    replace_packed_bank(app / "factory_assets.inc", packed)
    header = app / "core/patch_bank.h"
    header.write_text(header.read_text().replace("#define FMPM_PATCH_GROUP_COUNT 8", "#define FMPM_PATCH_GROUP_COUNT 4", 1))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fm1_base", type=Path)
    parser.add_argument("assets", type=Path, help="Local directory populated as listed in profiles/360/asset-inputs.txt")
    parser.add_argument("--output", type=Path, default=ROOT / "build" / "vlfm1-360")
    parser.add_argument("--rom", type=Path, help="Local VL70-m ROM for the 64 factory Internal setups")
    parser.add_argument("--sdk", type=Path, help="Local AC79 SDK tree (or set AC79_SDK)")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--host", action="store_true", help="Build the C panel simulator")
    mode.add_argument("--stage-only", action="store_true", help="Prepare the application and patched platform")
    args = parser.parse_args()
    try:
        platform, app = stage(args.fm1_base.resolve(), args.assets.resolve(), args.output.resolve(), args.rom)
        compact_stock_bank(app)
        if not args.stage_only:
            command = [sys.executable, str(platform / "tools" / "build.py"), str(app)]
            if args.host:
                command.append("--host")
            if args.sdk:
                command.extend(("--sdk", str(args.sdk.resolve())))
            subprocess.run(command, check=True)
        print(f"Application stage: {app}")
    except (OSError, ValueError, RuntimeError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()

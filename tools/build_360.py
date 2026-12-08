#!/usr/bin/env python3
"""Build the full-effects 360 MHz C profile using locally supplied Yamaha assets."""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
PROFILE = ROOT / "profiles" / "360"


def stage(platform, assets, output):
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
    for name in ("app.c", "app.h", "effect_resolver.inc", "home_lcd.inc", "home_lcd_font.inc",
                 "home_lcd_font-LICENSE.txt", "panel_lcd.inc", "voice_editor.inc"):
        shutil.copy2(ROOT / "fm1" / name, app / name)
    shutil.copytree(PROFILE / "source", app, dirs_exist_ok=True)
    for name in fields:
        target = app / name
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(assets / name, target)
    return local_platform, app


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fm1_base", type=Path)
    parser.add_argument("assets", type=Path, help="Local directory populated as listed in profiles/360/asset-inputs.txt")
    parser.add_argument("--output", type=Path, default=ROOT / "build" / "vlfm1-360")
    parser.add_argument("--sdk", type=Path, help="Local AC79 SDK tree (or set AC79_SDK)")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--host", action="store_true", help="Build the C panel simulator")
    mode.add_argument("--stage-only", action="store_true", help="Prepare the application and patched platform")
    args = parser.parse_args()
    try:
        platform, app = stage(args.fm1_base.resolve(), args.assets.resolve(), args.output.resolve())
        if not args.stage_only:
            command = [sys.executable, str(platform / "tools" / "build.py"), str(app)]
            if args.host:
                command.append("--host")
            if args.sdk:
                command.extend(("--sdk", str(args.sdk.resolve())))
            subprocess.run(command, check=True)
        print(f"Application stage: {app}")
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()

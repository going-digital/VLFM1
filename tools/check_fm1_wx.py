#!/usr/bin/env python3
"""Check saved WX Expand with strict fm1-emu, held notes, stepped breath and lip bend."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import shutil
import struct
import subprocess


CASES = (
    (0, "Mad-Tube", None),
    (1, "VintgLd", None),
    (23, "AnaWave", None),
    (89, "SimpleSy", None),
    (92, "SynHarmo", None),
    (108, "Claribo", None),
    (111, "AliBaba", None),
    (205, "WackSax-CC94-max", 127),
)


def launch(emulator, package, folder, env, *args):
    settings = os.environ.copy()
    for flag in ("FM1_STRICT", "FM1_LCD_INSTANT", "FM1_BENCH_NOKEYS"):
        settings.pop(flag, None)
    settings.update(env)
    with (folder / "run.log").open("w") as log:
        subprocess.run([emulator, "--fwsc", package, "--mhz", "360", *args],
                       cwd=folder, env=settings, stdout=log,
                       stderr=subprocess.STDOUT, check=True)


def prepare_setup(emulator, package, folder, cc):
    folder.mkdir(parents=True)
    (folder / "work").mkdir()
    buttons = "4200:GLO,4280:GLO^,"
    if cc == 11:
        buttons += "4410:e0:+1,4530:e2:+1,4650:e0:+1,4750:e0:+1,"
    else:
        buttons += "4410:e0:+1,4510:e0:+1,4610:e0:+1,"
    buttons += "4880:e2:+1,5050:SAVE,5130:SAVE^,5450:HOME,5530:HOME^"
    (folder / "script.txt").write_text(buttons + "\n")
    launch(emulator, package, folder, {"FM1_BENCH_KEYS": "@script.txt", "FM1_NO_PLAY": "1"},
           "--flash", "setup.bin", "--shot", "5800")
    return folder / "setup.bin"


def check_playback(emulator, package, elf_symbols, output, setup, cc, case):
    index, name, variation_send = case
    bank, program = divmod(index, 128)
    folder = output / f"cc{cc}" / name
    folder.mkdir(parents=True)
    shutil.copyfile(setup, folder / "flash.bin")
    controller = f"B0{cc:02X}"
    events = [
        "4200:mB00021", f"4210:mB020{bank:02X}", f"4220:mC0{program:02X}",
        f"4255:m{controller}30", "4300:m903C60", f"4460:m{controller}60",
        f"4650:m{controller}7F", "4770:mE00048", "4900:mE00040",
        f"5200:m{controller}32", f"5440:m{controller}76", "5570:mE00039", "5760:mE00040",
        f"6150:m{controller}7F", "6800:mE00049", "7100:mE00040", "7500:m803C00", "8000:mB07800",
    ]
    if variation_send is not None:
        events.insert(3, f"4230:mB05E{variation_send:02X}")
    (folder / "script.txt").write_text(",".join(events) + "\n")
    launch(emulator, package, folder, {
        "FM1_STRICT": "1", "FM1_BENCH_KEYS": "@script.txt", "FM1_BENCH_JSON": "bench.json",
        "FM1_BENCH_WAV": "audio.raw", "FM1_DUMPRAM": "ram.bin",
    }, "--flash", "flash.bin", "--bench", "8350")

    ram = (folder / "ram.bin").read_bytes()
    requests = elf_symbols["fmpm_requests"]
    display = elf_symbols["fmpm_display"]
    if tuple(ram[requests + 20:requests + 22]) != (cc == 11, 1):
        raise ValueError(f"CC{cc} {name}: saved breath and WX Expand settings failed to load")
    if tuple(ram[display + 9:display + 11]) != (bank, program) or ram[display + 15]:
        raise ValueError(f"CC{cc} {name}: wrong program or synth engine error")

    measurement = json.loads((folder / "bench.json").read_text())
    recording = (folder / "audio.raw").read_bytes()
    if len(recording) != measurement["audioFrames"] * 4:
        raise ValueError(f"CC{cc} {name}: incomplete PCM capture")
    # Each window covers held-note audio around a different part of the gesture.
    for start, end in ((760, 810), (950, 1000), (1100, 1180)):
        if not any(recording[start * 1024:end * 1024]):
            raise ValueError(f"CC{cc} {name}: no audio in refill window {start}–{end}")

    peak_us = struct.unpack_from("<I", ram, elf_symbols["fm1b_dbg"] + 8)[0]
    result = {"breath_cc": cc, "index": index, "patch": name, "wx_expand": True,
              "missed_refills": measurement["starvedHalves"], "peak_callback_us": peak_us}
    print(json.dumps(result), flush=True)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("firmware", type=Path)
    parser.add_argument("elf", type=Path)
    parser.add_argument("output", type=Path, help="New directory for the recordings and flash images")
    parser.add_argument("--emulator", default="fm1-live")
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    emulator = shutil.which(args.emulator)
    if emulator is None:
        parser.error(f"Cannot find emulator {args.emulator}")
    emulator = Path(emulator).resolve()
    package = args.firmware.resolve()
    output = args.output.resolve()
    symbols = {}
    for line in subprocess.check_output(["nm", "-n", args.elf], text=True).splitlines():
        fields = line.split()
        if len(fields) == 3:
            symbols[fields[2]] = int(fields[0], 16) - 0x1c00000

    output.mkdir(parents=True)
    with ThreadPoolExecutor(args.jobs) as executor:
        setups = {cc: executor.submit(prepare_setup, emulator, package, output / f"setup-cc{cc}", cc)
                  for cc in (2, 11)}
        tests = [executor.submit(check_playback, emulator, package, symbols, output, setups[cc].result(), cc, case)
                 for cc in (2, 11) for case in CASES]
        results = [test.result() for test in tests]
    (output / "results.json").write_text(json.dumps(results, indent=2) + "\n")
    return int(any(result["missed_refills"] for result in results))


if __name__ == "__main__":
    raise SystemExit(main())

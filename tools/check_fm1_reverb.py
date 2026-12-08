#!/usr/bin/env python3
"""Check factory reverb through the FM-1 panel simulator's stereo output."""

import argparse
from pathlib import Path
import re
from struct import iter_unpack
import subprocess
import tempfile
import wave


PHRASE = """wait 100
midi TRS B0 5D 00
midi TRS B0 5E 00
wav wind.wav
midi TRS B0 5B 7F
midi TRS B0 02 70
midi TRS 90 3C 60
wait 500
"""

TAIL = """midi TRS B0 5B 00
midi TRS 80 3C 00
wait 550
midi TRS C0 29 00
midi TRS B0 5B 7F
midi TRS 90 41 60
wait 500
midi TRS 80 41 00
wait 100
wavstop
expect engine_failed 0
expect program 41
"""

PANIC = """midi TRS B0 78 00
wait 250
wavstop
expect note 128
expect engine_failed 0
"""


def record(host, directory, name, script):
    path = directory / f"{name}.txt"
    path.write_text(script)
    subprocess.run([host, path, directory], check=True)
    with wave.open(str(directory / "wind.wav"), "rb") as audio:
        if (audio.getnchannels(), audio.getsampwidth()) != (2, 2):
            raise ValueError("Expected stereo 16-bit PCM")
        return audio.getframerate(), list(iter_unpack("<hh", audio.readframes(audio.getnframes())))


def check_stereo(result, start, end, expected, label):
    rate, samples = result
    span = samples[start * rate // 1000:end * rate // 1000]
    if not span:
        raise ValueError(f"{label}: the recording ended early")
    difference = max(abs(left - right) for left, right in span)
    if expected and difference <= 1:
        raise ValueError(f"{label}: expected stereo wet output")
    if not expected and difference != 0:
        raise ValueError(f"{label}: expected centered output")
    print(f"Checked {label}.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("simulator", type=Path, help="Panel simulator built with --host and --reverb-bank")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="fmpm-reverb-panel-") as folder:
        directory = Path(folder)
        result = record(args.simulator, directory, "release", PHRASE + TAIL)
        check_stereo(result, 270, 450, True, "factory reverb during a held note")
        check_stereo(result, 535, 575, True, "tail after CC91 zero and note-off")
        check_stereo(result, 1100, 1500, False, "change to a program with reverb off")
        result = record(args.simulator, directory, "panic", PHRASE + PANIC)
        check_stereo(result, 550, 730, False, "All Sound Off")
        rate, samples = result
        if any(left or right for left, right in samples[550 * rate // 1000:730 * rate // 1000]):
            raise ValueError("All Sound Off left audio on the output buses")
        result = record(args.simulator, directory, "dry", PHRASE.replace("5B 7F", "5B 00") + PANIC)
        check_stereo(result, 270, 450, False, "CC91 zero before the note")

        bank_test = directory / "factory.txt"
        with bank_test.open("w") as script:
            for bank in range(2):
                script.write(f"midi TRS B0 20 {bank:02X}\n")
                for program in range(128):
                    script.write("midi TRS B0 78 00\nwait 20\n")
                    script.write(f"midi TRS C0 {program:02X} 00\n")
                    script.write("wait 20\npeakreset\nmidi TRS B0 02 65\nmidi TRS 90 3C 60\nwait 400\n")
                    script.write(f"expect bank {bank}\nexpect program {program}\n")
                    script.write("expect peak_db_min -80\nmidi TRS 80 3C 00\nwait 30\n")
            script.write("expect engine_failed 0\n")
        run = subprocess.run([args.simulator, bank_test, directory], capture_output=True, text=True)
        if run.returncode:
            parser.exit(1, run.stdout + run.stderr)
        peaks = [float(level) for level in re.findall(r"^  ok peak (-?\d+\.\d+) dBFS", run.stdout, re.M)]
        if len(peaks) != 256:
            parser.exit(1, f"Expected 256 output-peak measurements, got {len(peaks)}.\n")
        quietest = min(range(len(peaks)), key=peaks.__getitem__)
        bank, program = divmod(quietest, 128)
        print(f"All 256 factory programs produced output through the panel mixer. "
              f"Quietest peak {peaks[quietest]:.1f} dBFS (bank {bank + 1}, program {program + 1}).")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Check the opt-in FM-1 drive build against the build with drive disabled."""

import argparse
import json
from pathlib import Path
import subprocess
import tempfile

from check_fm1_delay import phrase, sample_span
from check_fm1_reverb import record


def compare_bank(reference, candidate, directory, expected_changes):
    script = directory / "factory.txt"
    with script.open("w") as output:
        for bank in range(2):
            output.write(f"midi TRS B0 20 {bank:02X}\n")
            for program in range(128):
                output.write("midi TRS B0 78 00\nwait 30\n")
                output.write(f"midi TRS C0 {program:02X} 00\nwait 30\npeakreset\n")
                output.write(f"wav {bank}-{program}.wav\nmidi TRS B0 02 65\nmidi TRS 90 3C 60\n")
                output.write("wait 400\nexpect peak_db_min -80\nmidi TRS 80 3C 00\nwait 200\nwavstop\n")
        output.write("expect engine_failed 0\n")
    baseline, test = directory / "reference", directory / "candidate"
    for host, target in ((reference, baseline), (candidate, test)):
        target.mkdir()
        run = subprocess.run([host, script, target], capture_output=True, text=True)
        if run.returncode:
            raise ValueError(run.stdout + run.stderr)
    paths = sorted(baseline.glob("*.wav"))
    if len(paths) != 256:
        raise ValueError(f"Expected 256 saved factory recordings, got {len(paths)}")
    changed = {tuple(map(int, path.stem.split("-"))) for path in paths
               if path.read_bytes() != (test / path.name).read_bytes()}
    if changed != expected_changes:
        raise ValueError(f"Missing changes {sorted(expected_changes - changed)}, unexpected changes {sorted(changed - expected_changes)}")
    print(f"All 256 patches produced audio. The {256 - len(expected_changes)} other recordings were byte-identical.")


def check_zero_dry(reference, candidate, directory):
    for name, program in (("WarmBass", 38), ("ClavBass", 8)):
        script = phrase(program, 0, "wait 300")
        baseline = record(reference, directory, "zero-dry-reference", script)
        trial = record(candidate, directory, "zero-dry-drive", script)
        if any(left or right for left, right in baseline[1]):
            raise ValueError(f"{name} reference did not have silent output with system sends muted")
        signal = sample_span(trial, 90, 210)
        if max(abs(sample) for frame in signal for sample in frame) < 5:
            raise ValueError(f"{name} did not produce an audible insert output with the system sends muted")
        panic = record(candidate, directory, "drive-panic",
                       script.replace("midi TRS 80 3C 00", "midi TRS B0 78 00"))
        if any(left or right for left, right in sample_span(panic, 240, 400)):
            raise ValueError(f"{name} still produced output after All Sound Off")
        print(f"{name} produced audio with CC91 and CC94 set to zero.")


def check_amp(simulator, directory):
    def capture(program, level=None, pan=64, panic=False):
        end = "wait 350"
        script = phrase(program, level, end).replace("wav wind.wav", f"midi TRS B0 0A {pan:02X}\nwav wind.wav")
        if panic:
            script = script.replace("midi TRS 80 3C 00", "midi TRS B0 78 00")
        return record(simulator, directory, "amp", script)

    comp = capture(77)
    peak = max(abs(sample) for frame in sample_span(comp, 80, 210) for sample in frame)
    if peak < 5 or any(left or right for left, right in capture(77, 0)[1]):
        raise ValueError("Comp Gtr's Amp Simulator output should follow CC94 with reverb disabled")
    if comp != capture(77, pan=0) or comp != capture(77, pan=127):
        raise ValueError("The Comp Gtr insert send should keep its fixed stereo balance")
    if any(left or right for left, right in sample_span(capture(77, panic=True), 240, 440)):
        raise ValueError("Comp Gtr's Amp Simulator produced a tail after All Sound Off")
    if capture(40, 0) == capture(40, 127):
        raise ValueError("CC94 did not change Box Bass's system Amp Simulator mix")
    if capture(19, 0) != capture(19, 127):
        raise ValueError("CC94 changed OsciLead's Amp Simulator insert")
    print("Verified the two Amp Simulator system sends and the OsciLead insert over TRS MIDI.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, help="Panel simulator without the software drive option")
    parser.add_argument("candidate", type=Path, help="Matching simulator with --experimental-software-drive")
    parser.add_argument("bank", type=Path, help="Native factory insert JSON")
    parser.add_argument("--amp", action="store_true", help="Check the Amp Simulator with matching drive options")
    args = parser.parse_args()
    capture = json.loads(args.bank.read_text())
    if args.amp:
        records, expected_count = capture["variation_amp"], 7
    else:
        records = [item for item in (*capture["inserts"], *capture["variation_drive"])
                   if item["type"] in ("Distortion", "Overdrive")]
        expected_count = 18
    changed = {(item["bank"] - 1, item["program"] - 1) for item in records}
    if len(changed) != expected_count:
        parser.error(f"Expected {expected_count} effect assignments, got {len(changed)}")
    with tempfile.TemporaryDirectory(prefix="fmpm-drive-panel-") as folder:
        directory = Path(folder)
        reference, candidate = args.reference.resolve(), args.candidate.resolve()
        if args.amp:
            check_amp(candidate, directory)
        else:
            check_zero_dry(reference, candidate, directory)
        compare_bank(reference, candidate, directory, changed)


if __name__ == "__main__":
    main()

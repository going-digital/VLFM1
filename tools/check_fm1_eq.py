#!/usr/bin/env python3
"""Check factory EQ in the FM-1 panel mixer over external MIDI."""

import argparse
import json
from pathlib import Path
import tempfile

from check_fm1_reverb import record


def phrase(bank, program, send):
    return f"""wait 100
midi TRS B0 20 {bank - 1:02X}
midi TRS C0 {program - 1:02X} 00
midi TRS B0 5B {send:02X}
midi TRS B0 02 70
wait 100
wav wind.wav
midi TRS 90 3C 60
wait 500
midi TRS B0 78 00
wait 100
wavstop
expect bank {bank - 1}
expect program {program - 1}
expect note 128
expect engine_failed 0
"""


def check_pair(reference, candidate, directory, bank, program, send):
    script = phrase(bank, program, send)
    rate, original = record(reference, directory, "reference", script)
    actual_rate, eq = record(candidate, directory, "candidate", script)
    if actual_rate != rate or len(eq) != len(original):
        raise ValueError("The simulator recordings have different frame counts or rates")
    if len(eq) < rate * 59 // 100 or any(left or right for left, right in eq[rate * 53 // 100:]):
        raise ValueError(f"All Sound Off left EQ audio for bank {bank} program {program}")
    return original[:rate // 2], eq[:rate // 2]


def reverb_difference(original, eq):
    # L–R cancels the centered direct bus and exposes the reverb return.
    return max(abs((left - right) - (old_left - old_right))
               for (left, right), (old_left, old_right) in zip(eq, original))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, help="Panel simulator with reverb and without EQ")
    parser.add_argument("candidate", type=Path, help="Panel simulator with reverb and EQ")
    parser.add_argument("bank", type=Path, help="Output of capture_factory_inserts.py")
    args = parser.parse_args()
    reference, candidate = args.reference.resolve(), args.candidate.resolve()
    capture = json.loads(args.bank.read_text())
    patches = [patch for patch in capture["inserts"] if patch["type"] == "3-band EQ"]
    if len(patches) != 11:
        parser.error("Expected 11 factory EQ assignments")
    with tempfile.TemporaryDirectory(prefix="fmpm-eq-panel-") as folder:
        path = Path(folder)
        for patch in patches:
            bank, program = patch["bank"], patch["program"]
            if (bank, program) == (1, 77):
                # Comp Gtr has the factory direct level set to zero.
                original, eq = check_pair(reference, candidate, path, bank, program, 127)
                if reverb_difference(original, eq) <= 2:
                    raise ValueError("Comp Gtr EQ did not reach the stereo reverb send")
                continue
            original, eq = check_pair(reference, candidate, path, bank, program, 0)
            if original == eq or not any(left or right for left, right in eq):
                raise ValueError(f"EQ signal missing for {patch['name']}")
            if any(left != right for left, right in eq):
                raise ValueError(f"Expected centered direct signal for {patch['name']}")
        print("Verified EQ output on all 11 factory assignments over TRS MIDI.")

        for patch in capture.get("variation_eq", ()):
            bank, program = patch["bank"], patch["program"]
            original, eq = check_pair(reference, candidate, path, bank, program, 31)
            if reverb_difference(original, eq) <= 2:
                raise ValueError(f"{patch['name']} Variation EQ did not reach the stereo reverb send")
            _, eq = check_pair(reference, candidate, path, bank, program, 0)
            if any(left or right for left, right in eq):
                raise ValueError(f"{patch['name']} unexpectedly produced direct sound")
            print(f"Verified {patch['name']} Variation EQ and its reverb-only routing.")

        original, eq = check_pair(reference, candidate, path, 1, 1, 127)
        if original != eq:
            raise ValueError("Enabling EQ changed an unassigned patch")
        print("An unassigned patch retained identical stereo output.")

        original, eq = check_pair(reference, candidate, path, 1, 9, 127)
        if reverb_difference(original, eq) <= 2:
            raise ValueError("EQ did not reach the stereo reverb send")
        print("SuperBas EQ reached the reverb send. All Sound Off cleared every trial.")


if __name__ == "__main__":
    main()

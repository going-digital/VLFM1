#!/usr/bin/env python3
"""Exercise factory delay routing over simulated TRS MIDI."""

import argparse
from pathlib import Path
import tempfile

from check_fm1_reverb import record


def phrase(program, variation_send, ending):
    send = "" if variation_send is None else f"midi TRS B0 5E {variation_send:02X}\n"
    return f"""wait 50
midi TRS C0 {program - 1:02X} 00
midi TRS B0 5B 00
{send}midi TRS B0 02 72
wait 50
wav wind.wav
midi TRS 90 3C 60
wait 220
midi TRS 80 3C 00
{ending}
wavstop
expect note 128
expect engine_failed 0
"""


def sample_span(result, start_ms, end_ms):
    rate, stereo = result
    first, last = start_ms * rate // 1000, end_ms * rate // 1000
    if len(stereo) < last:
        raise ValueError("Delay L/R recording ended early")
    return stereo[first:last]


def stereo_difference(samples):
    return max(abs(left - right) for left, right in samples)


def check_lcr(reference, candidate, path):
    phrase_off = phrase(2, 0, "wait 650")
    phrase_on = phrase(2, 127, "wait 650")
    no_effect = record(reference, path, "lcr-reference", phrase_on)
    muted = record(candidate, path, "lcr-cc94-zero", phrase_off)
    if no_effect != muted or any(left or right for left, right in muted[1]):
        raise ValueError("VintgLd output with all implemented sends muted")
    enabled = record(candidate, path, "lcr-cc94-max", phrase_on)
    factory = record(candidate, path, "lcr-factory-send", phrase(2, None, "wait 650"))
    factory_peak = max(abs(sample) for frame in factory[1] for sample in frame)
    maximum_peak = max(abs(sample) for frame in enabled[1] for sample in frame)
    if not 2 < factory_peak < maximum_peak:
        raise ValueError("VintgLd did not produce the expected echo at its factory send")
    if any(left or right for left, right in sample_span(enabled, 0, 375)):
        raise ValueError("VintgLd produced sound before the first delay tap")
    _, samples = enabled
    left = next((i for i, (left, _) in enumerate(samples) if abs(left) >= 3), None)
    right = next((i for i, (_, right) in enumerate(samples) if abs(right) >= 3), None)
    if left is None or right is None or not 540 <= left - right <= 600:
        raise ValueError("VintgLd did not produce the two expected stereo arrivals")
    print(f"Verified VintgLd's system Delay L/C/R response to CC94, with {left - right} frames between channels.")

    inserted = record(candidate, path, "lcr-insert", phrase(15, 0, "wait 580"))
    if stereo_difference(sample_span(inserted, 30, 160)) != 0:
        raise ValueError("Wynth produced stereo output before the left tap")
    if stereo_difference(sample_span(inserted, 182, 230)) <= 2:
        raise ValueError("Wynth did not produce the left tap")
    if record(candidate, path, "lcr-insert-cc94", phrase(15, 127, "wait 580")) != inserted:
        raise ValueError("CC94 changed Wynth's insertion delay")
    print("Verified the Wynth insert and its independence from the system send control.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, help="Packed-reverb panel simulator without Delay L/R")
    parser.add_argument("candidate", type=Path, help="Panel simulator with Delay L/R")
    parser.add_argument("--lcr-reference", type=Path, help="Delay L/R-only simulator when verifying a Delay L/C/R build")
    args = parser.parse_args()
    reference, candidate = args.reference.resolve(), args.candidate.resolve()
    with tempfile.TemporaryDirectory(prefix="fmpm-delay-panel-") as folder:
        path = Path(folder)
        # Waterphn's factory taps are about 250 ms and 375 ms. It has a low
        # wet setting, and the direct bus starts centered with CC91 zero.
        insert_script = phrase(64, 0, "wait 580")
        baseline = record(reference, path, "insert-reference", insert_script)
        insert = record(candidate, path, "insert", insert_script)
        if stereo_difference(sample_span(insert, 30, 240)) != 0:
            raise ValueError("Waterphn had stereo output before its first delayed tap")
        if stereo_difference(sample_span(insert, 275, 360)) <= 2:
            raise ValueError("Waterphn's first stereo tap was missing after note-off")
        if stereo_difference(sample_span(baseline, 275, 360)) != 0:
            raise ValueError("Expected the reverb-only reference to remain centered")
        print("Verified Waterphn's inserted echo after note-off with reverb send at zero.")

        # Mad Tube sends into a centered system delay, then into reverb.
        # Its approximately 470 ms first echo must respond to CC94.
        sys_off = phrase(1, 0, "wait 650")
        sys_on = phrase(1, 127, "wait 650")
        silent_send = record(candidate, path, "system-cc94-zero", sys_off)
        absent = record(reference, path, "system-reference", sys_on)
        if silent_send != absent:
            raise ValueError("CC94 zero did not leave the existing output intact")
        present = record(candidate, path, "system-cc94-max", sys_on)
        if sample_span(present, 0, 450) != sample_span(absent, 0, 450):
            raise ValueError("Mad Tube's system delay altered the direct signal before its tap")
        calculated = sample_span(present, 500, 670)
        reference_tail = sample_span(absent, 500, 670)
        if max(abs(left - old_left) for (left, _), (old_left, _) in zip(calculated, reference_tail)) <= 2:
            raise ValueError("CC94 max did not produce Mad Tube's system echo")
        if stereo_difference(calculated) <= 2:
            raise ValueError("Mad Tube delay did not reach the stereo reverb return")
        print("Verified the CC94 system delay and its send to stereo reverb.")

        # Brassyn's factory send is zero. Its assigned delay must still be
        # available when the controller raises CC94.
        brass_off = phrase(102, 0, "wait 650")
        brass_on = phrase(102, 127, "wait 650")
        quiet = record(candidate, path, "brassyn-cc94-zero", brass_off)
        enabled = record(candidate, path, "brassyn-cc94-max", brass_on)
        if (sample_span(quiet, 0, 220) != sample_span(enabled, 0, 220) or
                sample_span(quiet, 420, 680) == sample_span(enabled, 420, 680)):
            raise ValueError("CC94 did not enable Brassyn's dormant system delay")
        print("Verified CC94 can enable Brassyn's assigned delay from a factory send of zero.")

        panic = phrase(1, 127, "midi TRS B0 78 00\nwait 650")
        cleared = record(candidate, path, "clear", panic)
        if any(left or right for left, right in sample_span(cleared, 475, 755)):
            raise ValueError("All Sound Off did not clear the delay history")
        change = phrase(1, 127, "midi TRS C0 29 00\nwait 650")
        replaced = record(candidate, path, "changed", change)
        changed_reference = record(reference, path, "changed-reference", change)
        if sample_span(replaced, 475, 755) != sample_span(changed_reference, 475, 755):
            raise ValueError("Program change left an echo from the prior patch")
        print("Verified All Sound Off and program change clear pending echoes.")
        if args.lcr_reference:
            check_lcr(args.lcr_reference.resolve(), candidate, path)


if __name__ == "__main__":
    main()

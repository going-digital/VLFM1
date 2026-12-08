#!/usr/bin/env python3
"""Check the FM-1 Chorus and Phaser buses through the panel simulator."""

import argparse
from pathlib import Path
import tempfile

from check_fm1_delay import phrase, sample_span, stereo_difference
from check_fm1_reverb import record


def check_symphonic(host, reference, directory):
    def settings(bank, program, send):
        return (f"wait 50\nmidi TRS B0 20 {bank:02X}\nmidi TRS C0 {program:02X} 00\n"
                f"midi TRS B0 5D {send:02X}\nmidi TRS B0 5B 00\nmidi TRS B0 5E 00\n"
                "midi TRS B0 02 72\nwait 50\nwav wind.wav\nmidi TRS 90 3C 60\n")

    end = "midi TRS 80 3C 00\nwait 300\nwavstop\nexpect note 128\nexpect engine_failed 0\n"
    silent = settings(1, 121, 0) + "wait 350\n" + end
    if record(host, directory, "symphonic-send-zero", silent) != record(reference, directory, "symphonic-bypass", silent):
        raise ValueError("Symphonic changed WahUpHp with CC93, CC94 and CC91 at zero")

    # Bigger has the largest factory offset and depth. Its two runs
    # through the oscillator period also exercise the shared history.
    for name, bank, program in (("wah", 1, 121), ("bigger", 0, 20)):
        held = settings(bank, program, 127) + "wait 24500\n"
        trial = record(host, directory, name, held + end)
        if min(stereo_difference(sample_span(trial, start, start + 200)) for start in (80, 12000, 24000)) <= 4:
            raise ValueError(f"Symphonic did not sustain the stereo return for {name}")

    clear = settings(1, 121, 127) + "wait 350\nmidi TRS B0 78 00\nwait 300\nwavstop\nexpect note 128\n"
    cleared = record(host, directory, "symphonic-reset", clear)
    if any(left or right for left, right in sample_span(cleared, 380, 600)):
        raise ValueError("Symphonic retained history after All Sound Off")
    print("Verified Symphonic CC93, sustained stereo for WahUpHp and Bigger, and history reset.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, help="Panel simulator with Delay L/C/R")
    parser.add_argument("candidate", type=Path, help="Matching simulator with factory modulation")
    parser.add_argument("--symphonic-reference", type=Path, help="Matching modulation build without Symphonic")
    args = parser.parse_args()

    def peak(samples):
        return max(abs(value) for frame in samples for value in frame)

    with tempfile.TemporaryDirectory(prefix="fmpm-modulation-panel-") as folder:
        directory = Path(folder)

        def capture(name, program, cc93, cc94, *, reference=False, ending="wait 650"):
            script = phrase(program, cc94, ending).replace("wav wind.wav",
                                                          f"midi TRS B0 5D {cc93:02X}\nwav wind.wav")
            host = args.reference if reference else args.candidate
            return record(host.resolve(), directory, name, script)

        dry = capture("chorus-off", 12, 0, 0)  # Igneous, factory Chorus send zero.
        if dry != capture("chorus-reference", 12, 0, 0, reference=True):
            raise ValueError("The dormant Chorus changed the previous dry output")
        chorus = capture("chorus-on", 12, 127, 0)
        if peak(sample_span(chorus, 80, 210)) <= 4 or stereo_difference(sample_span(chorus, 80, 210)) <= 4:
            raise ValueError("CC93 did not enable stereo Chorus from a factory send of zero")
        live_script = phrase(12, 0, "wait 350").replace("wait 220", """wait 120
midi TRS B0 5D 7F
wait 250
midi TRS B0 5D 00
wait 60""")
        live = record(args.candidate.resolve(), directory, "chorus-held", live_script)
        if (stereo_difference(sample_span(live, 50, 110)) or
                stereo_difference(sample_span(live, 200, 350)) <= 4 or
                stereo_difference(sample_span(live, 377, 400)) <= 4):
            raise ValueError("Held-note CC93 sweep did not add Chorus and leave a tail after mute")

        silent = capture("phaser-and-delay-off", 2, 0, 0)
        direct = capture("phaser-only", 2, 127, 0)
        delay = capture("delay-into-phaser", 2, 0, 127)
        delay_reference = capture("delay-without-phaser", 2, 0, 127, reference=True)
        if peak(silent[1]) or peak(sample_span(direct, 60, 210)) <= 4:
            raise ValueError("VintgLd's zero-dry path did not respond independently to CC93")
        if stereo_difference(sample_span(direct, 60, 210)) <= 4:
            raise ValueError("The Phaser-only path did not produce a stereo return")
        if sample_span(delay_reference, 470, 700) == sample_span(delay, 470, 700):
            raise ValueError("VintgLd's independent delay send did not feed Phaser")

        insert = capture("variation-insert", 6, 0, 0)  # Whizzer, Flanger insert
        if (insert == capture("variation-insert-reference", 6, 0, 0, reference=True) or
                insert != capture("variation-insert-cc94", 6, 0, 127)):
            raise ValueError("The Flanger insert did not process audio independently of CC94")
        system_off = capture("variation-system-zero", 29, 0, 0)  # Fnground, system Flanger
        system_on = capture("variation-system-enabled", 29, 0, 127)
        if system_off == system_on or stereo_difference(sample_span(system_on, 80, 210)) <= 4:
            raise ValueError("CC94 did not enable system Flanger independently of CC93")

        for program, cc93, cc94 in ((12, 127, 0), (2, 127, 127), (6, 0, 0), (29, 127, 127)):
            for action in ("midi TRS B0 78 00", f"midi TRS C0 {program - 1:02X} 00"):
                cleared = capture("reset", program, cc93, cc94, ending=action + "\nwait 650")
                if peak(sample_span(cleared, 270, 750)):
                    raise ValueError(f"Program {program} retained its effect history after {action}")
        print("Verified live Chorus and Phaser sends, Variation routes, and history resets.")
        if args.symphonic_reference:
            check_symphonic(args.candidate.resolve(), args.symphonic_reference.resolve(), directory)


if __name__ == "__main__":
    main()

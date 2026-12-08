#!/usr/bin/env python3
"""Check the FM-1 Cross Delay insert and system bus through the panel simulator."""

import argparse
import json
from pathlib import Path
from tempfile import TemporaryDirectory

from check_fm1_delay import phrase, sample_span, stereo_difference
from check_fm1_drive import compare_bank
from check_fm1_reverb import record
from pack_factory import preset_tables
from replay_rom_demos import demo_script


def check_insert(reference, candidate, directory):
    def capture(host, send, ending):
        script = phrase(90, send, ending).replace("wav wind.wav", "midi TRS B0 5D 00\nwav wind.wav")
        return record(host, directory, "simple-sy", script)

    dry = capture(reference, 0, "wait 900")
    cross = capture(candidate, 0, "wait 900")
    if cross != capture(candidate, 127, "wait 900"):
        raise ValueError("CC94 changed the SimpleSy insert")
    if stereo_difference(sample_span(dry, 320, 900)):
        raise ValueError("Unexpected stereo signal in the isolated dry SimpleSy reference")
    # Both echoes play after the 220 ms note-off. This uses the largest
    # combined factory allocation because SimpleSy also has long reverb.
    if stereo_difference(sample_span(cross, 80, 345)) or any(
            stereo_difference(sample_span(cross, start, end)) <= 4 for start, end in ((350, 485), (585, 815))):
        raise ValueError("SimpleSy did not produce both expected post-release echoes")
    silence = capture(candidate, 0, "midi TRS B0 78 00\nwait 900")
    if any(left or right for left, right in sample_span(silence, 245, 1000)):
        raise ValueError("All Sound Off retained Cross Delay history")
    print("Verified SimpleSy's two post-release echoes, CC94 independence and history reset.")


def check_system(reference, candidate, directory, research):
    emulation = research / "analysis/emulation"
    tables = preset_tables((research / "vl70m_swapped.bin").read_bytes())
    script, _ = demo_script(emulation / "demos/03_Shakuha!.tsv", emulation / "all_demos", tables)
    setup = script.split("wav 03_Shakuha!.wav\n", 1)[0]
    end = "midi TRS 80 3E 00\nwait 780\nwavstop\nexpect bank 2\nexpect note 128\nexpect engine_failed 0\n"

    def capture(host, send):
        script = setup + (f"midi TRS B0 5B 00\nmidi TRS B0 5D 00\nmidi TRS B0 5E {send:02X}\n"
                          "midi TRS B0 02 72\nwait 40\nwav wind.wav\nmidi TRS 90 3E 60\nwait 220\n") + end
        return record(host, directory, "shakuha", script)

    disabled = capture(candidate, 0)
    enabled = capture(candidate, 127)
    if disabled != capture(reference, 0) or stereo_difference(sample_span(disabled, 220, 800)):
        raise ValueError("Turning off CC94 did not isolate Shakuha!'s dry bus")
    if stereo_difference(sample_span(enabled, 80, 160)) or stereo_difference(sample_span(enabled, 205, 470)) <= 4:
        raise ValueError("Shakuha! did not produce the expected Cross Delay return")
    print("Verified Shakuha! USB import and independent system Cross Delay send.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, help="Matching simulator without Cross Delay")
    parser.add_argument("candidate", type=Path, help="Simulator with Cross Delay")
    parser.add_argument("bank", type=Path, help="Native factory Echo/Cross Delay capture")
    parser.add_argument("research", type=Path, help="Local VL70-m research checkout")
    args = parser.parse_args()
    reference, candidate = args.reference.resolve(), args.candidate.resolve()
    records = json.loads(args.bank.read_text())["echo_cross"]
    changed = {(row["bank"] - 1, row["program"] - 1) for row in records if row["algorithm"] == "Cross Delay"}
    if len(changed) != 4:
        parser.error("Expected four factory Cross Delay assignments")
    with TemporaryDirectory(prefix="fmpm-cross-delay-panel-") as folder:
        directory = Path(folder)
        check_insert(reference, candidate, directory)
        check_system(reference, candidate, directory, args.research)
        compare_bank(reference, candidate, directory, changed)


if __name__ == "__main__":
    main()

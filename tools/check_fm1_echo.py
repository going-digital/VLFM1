#!/usr/bin/env python3
"""Check Echo's captured mixer routing and five FM-1 factory assignments."""

import argparse
import json
from pathlib import Path
from tempfile import TemporaryDirectory

from capture_factory_modulation import live_mixer
from capture_factory_reverb import capture_class
from check_fm1_delay import phrase, sample_span, stereo_difference
from check_fm1_drive import compare_bank
from check_fm1_reverb import record
from check_nrpn import execute
from check_reverb_layout import patch_settings


def check_h8_mixer(research, programs):
    rom = (research / "vl70m_swapped.bin").read_bytes()
    analysis = research / "analysis"
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    capture = capture_class(analysis)
    settings = list(patch_settings(rom))
    for (bank, program), row in programs.items():
        part, effects = settings[bank * 128 + program]
        for reverb, variation in ((0, 0), (127, 127)):
            changed = bytearray(part)
            changed[0x13:0x15] = (reverb, variation)
            cpu = live_mixer(capture, rom, ram, changed, effects)
            execute(cpu, 0x5090)
            execute(cpu, 0x536E)
            unchanged = [cpu.writes[9, slot] for slot in (0x3A, 0x3B)]
            direct = [cpu.writes[9, slot] for slot in (0x32, 0x38, 0x39)]
            if unchanged != row["mix_codes"]["to_reverb"] or direct != [255, 255, 255]:
                raise ValueError(f"Unexpected Echo-to-reverb routing for {row['name']}")
    print("H8 verified that the Echo-to-reverb path stays independent of the part sends.")


def check_ali_baba(host, directory):
    script = phrase(112, 0, "wait 950").replace("wav wind.wav", "midi TRS B0 5D 00\nwav wind.wav")
    script = script.replace("wait 220", "wait 80")
    actual = record(host, directory, "echo", script)
    other_sends = script.replace("5B 00", "5B 7F").replace("5E 00", "5E 7F")
    if actual != record(host, directory, "echo-other-sends", other_sends):
        raise ValueError("The part reverb or Variation send affected the Echo insert")
    if (stereo_difference(sample_span(actual, 20, 160)) or
            min(stereo_difference(sample_span(actual, a, b)) for a, b in ((171, 270), (322, 530))) <= 4):
        raise ValueError("AliBaba did not produce the expected stereo Echo returns after note-off")
    panic = script.replace("80 3C 00", "B0 78 00")
    if any(left or right for left, right in sample_span(record(host, directory, "echo-panic", panic), 110, 910)):
        raise ValueError("Echo produced a tail after All Sound Off")
    print("AliBaba played stereo echoes after note-off and cleared both delay and reverb on All Sound Off.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path, help="Matching simulator without Echo")
    parser.add_argument("candidate", type=Path, help="Simulator with Echo")
    parser.add_argument("bank", type=Path, help="Native factory Echo/Cross Delay capture")
    parser.add_argument("research", type=Path, help="Local VL70-m research checkout")
    args = parser.parse_args()
    rows = json.loads(args.bank.read_text())["echo_cross"]
    programs = {(row["bank"] - 1, row["program"] - 1): row for row in rows if row["algorithm"] == "Echo"}
    if len(programs) != 5:
        parser.error("Expected five factory Echo assignments")
    check_h8_mixer(args.research, programs)
    with TemporaryDirectory(prefix="fmpm-echo-panel-") as folder:
        directory = Path(folder)
        check_ali_baba(args.candidate.resolve(), directory)
        compare_bank(args.reference.resolve(), args.candidate.resolve(), directory, programs.keys())


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Check the three factory Reverse Gate inserts through the FM-1 panel simulator."""

import argparse
from pathlib import Path
from tempfile import TemporaryDirectory

from check_fm1_delay import phrase, sample_span, stereo_difference
from check_fm1_drive import compare_bank
from check_fm1_reverb import record
from check_reverb_layout import patch_settings
from fm1_early_ref_assets import REVERSE_GATE_TYPE


def check_routes(candidate, directory, indices):
    def play(index, send=0, pan=64, ending="wait 400"):
        controls = f"midi TRS B0 5B {send:02X}\nmidi TRS B0 5D {send:02X}\nmidi TRS B0 0A {pan:02X}\nwait 20\n"
        script = phrase(index + 1, send, ending).replace("wav wind.wav", controls + "wav wind.wav")
        return record(candidate, directory, "reverse-gate", script)

    for index in indices:
        isolated = play(index)
        if stereo_difference(sample_span(isolated, 75, 215)) <= 4:
            raise ValueError(f"Program {index + 1} did not produce a stereo Reverse Gate return")
        if isolated != play(index, send=127):
            raise ValueError(f"Program {index + 1}'s insert changed with the part sends")
        panic = play(index, ending="midi TRS B0 78 00\nwait 400")
        if any(left or right for left, right in sample_span(panic, 250, 600)):
            raise ValueError(f"Program {index + 1} retained reflection audio after All Sound Off")

    # TekBass keeps a panned direct signal alongside a stereo insert return.
    left = sample_span(play(49, pan=1), 75, 215)
    right = sample_span(play(49, pan=127), 75, 215)
    if max(abs(l) for l, _ in left) <= max(abs(r) for _, r in left) * 2:
        raise ValueError("TekBass's direct signal did not follow hard-left pan")
    if max(abs(r) for _, r in right) <= max(abs(l) for l, _ in right) * 2:
        raise ValueError("TekBass's direct signal did not follow hard-right pan")
    print("Verified all three stereo inserts, TekBass's dry pan, independent part sends and All Sound Off.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("research", type=Path)
    args = parser.parse_args()
    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    indices = [index for index, (_, effects) in enumerate(patch_settings(rom))
               if effects[41:43] == REVERSE_GATE_TYPE and effects[67:69] == b"\0\0"]
    if indices != [8, 49, 50]:
        raise ValueError(f"Unexpected factory Reverse Gate set {indices}")
    with TemporaryDirectory(prefix="fmpm-reverse-gate-") as name:
        directory = Path(name)
        reference, candidate = args.reference.resolve(), args.candidate.resolve()
        check_routes(candidate, directory, indices)
        compare_bank(reference, candidate, directory, {divmod(index, 128) for index in indices})


if __name__ == "__main__":
    main()

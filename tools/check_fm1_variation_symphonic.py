#!/usr/bin/env python3
"""Check the four Variation Symphonic inserts through the panel simulator."""

import argparse
from pathlib import Path
from tempfile import TemporaryDirectory

from check_fm1_delay import phrase, sample_span, stereo_difference
from check_fm1_drive import compare_bank
from check_fm1_reverb import record
from check_reverb_layout import patch_settings
from pack_factory import factory_records


def check_routes(simulator, directory, patches):
    def play(bank, program, *, send=0, reverb=0, ending="wait 400"):
        script = phrase(program + 1, send, ending)
        script = script.replace("wait 50\nmidi", f"wait 50\nmidi TRS B0 20 {bank:02X}\nmidi", 1)
        controls = [
            f"midi TRS B0 5B {send:02X}",
            f"midi TRS B0 5D {send:02X}",
            f"sysex f043105702010c{reverb:02x}f7",
            "wait 20",
        ]
        script = script.replace("wav wind.wav", "\n".join(controls) + "\nwav wind.wav")
        return record(simulator, directory, "variation-symphonic", script)

    for (bank, program), name in patches.items():
        isolated = play(bank, program)
        playing = sample_span(isolated, 75, 215)
        if stereo_difference(playing) <= 4:
            raise ValueError(f"{name} did not produce a stereo Symphonic insert")
        if isolated != play(bank, program, send=127):
            raise ValueError(f"{name}'s isolated insert changed with part sends")
        panic = play(bank, program, ending="midi TRS B0 78 00\nwait 400")
        if any(left or right for left, right in sample_span(panic, 250, 600)):
            raise ValueError(f"{name} retained Symphonic audio after All Sound Off")

    (bank, program), = (item for item, name in patches.items() if name == "AnaSquid")
    # The live return controls the saved insert-to-reverb route. CC91
    # addresses the separate part send, which is muted on these inserts.
    send_muted = play(bank, program)
    wet = play(bank, program, reverb=64)
    if sample_span(wet, 300, 500) == sample_span(send_muted, 300, 500):
        raise ValueError("AnaSquid's insert did not reach the saved reverb send")
    if wet != play(bank, program, send=127, reverb=64):
        raise ValueError("AnaSquid's saved reverb send changed with part sends")
    print("Verified stereo inserts on all four programs, independent of part sends, and AnaSquid's reverb route.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("candidate", type=Path)
    parser.add_argument("research", type=Path)
    args = parser.parse_args()
    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    patches = {divmod(index, 128): record[:8].decode("ascii").strip()
               for index, ((_, effects), record) in enumerate(zip(patch_settings(rom), factory_records(rom)))
               if effects[41:43] == b"\x44\x00" and effects[67:69] == b"\x00\x00"}
    if len(patches) != 4:
        raise ValueError(f"Expected four factory Symphonic inserts, got {patches}")
    with TemporaryDirectory(prefix="fmpm-variation-symphonic-") as folder:
        directory = Path(folder)
        check_routes(args.candidate.resolve(), directory, patches)
        compare_bank(args.reference.resolve(), args.candidate.resolve(), directory, set(patches))


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Check native insert routing and generate an isolated factory-patch MIDI probe."""

import argparse
import csv
from dataclasses import dataclass
from pathlib import Path

from capture_factory_reverb import EFFECTS, capture_class
from check_nrpn import PART, execute
from check_reverb_layout import patch_settings
from probe_vl70m_flanger import Sequence


DIRECT = (0x46, 0x57)
REVERB = (0x32,)
VARIATION_INPUT = (0x10, 0x11)
DISTORTION_INPUT = (0x25,)
VARIATION_RETURN = (0x4A, 0x5B)
VARIATION_PART = (2, 1, 0x5B)
DISTORTION_PART = (3, 0, 0x0C)
VARIATION_LEVEL = (2, 1, 0x56)


@dataclass(frozen=True)
class Trial:
    name: str
    program: int
    label: str
    reverb_off: bool = False
    edit: tuple[int, int, int] | None = None
    value: int = 0


TRIALS = (
    Trial("WarmBass", 38, "factory"),
    Trial("WarmBass", 38, "reverb-send-zero", True),
    Trial("WarmBass", 38, "variation-eq-only", True, DISTORTION_PART, 127),
    Trial("WarmBass", 38, "overdrive-only", True, VARIATION_PART, 127),
    Trial("ClavBass", 8, "factory"),
    Trial("ClavBass", 8, "reverb-send-zero", True),
    Trial("ClavBass", 8, "variation-drive-unassigned", True, VARIATION_PART, 127),
    Trial("Comp Gtr", 77, "factory"),
    Trial("Comp Gtr", 77, "reverb-send-zero", True),
    Trial("Comp Gtr", 77, "variation-return-zero", True, VARIATION_LEVEL),
    Trial("Comp Gtr", 77, "distortion-eq-unassigned", True, DISTORTION_PART, 127),
)


def generate(output, channel, device):
    sequence = Sequence(channel, device)
    sequence.cc(0, 0, 33)
    sequence.cc(10, 32, 0)
    program_change = 0xC0 | sequence.channel
    note_on = 0x90 | sequence.channel
    note_off = 0x80 | sequence.channel
    rows = []
    for index, trial in enumerate(TRIALS):
        start = 100 + index * 1900
        sequence.event(start, bytes((program_change, 0)))  # Leave the probe patch to clear its working edits.
        sequence.event(start + 100, bytes((program_change, trial.program - 1)))
        if trial.reverb_off:
            sequence.cc(start + 330, 91, 0)
        if trial.edit:
            sequence.parameter(start + 370, trial.edit, trial.value)
        sequence.cc(start + 410, 2, 104)
        sequence.event(start + 500, bytes((note_on, 55, 100)))
        sequence.event(start + 1300, bytes((note_off, 55, 0)))
        sequence.cc(start + 1350, 2, 0)
        rows.append((trial.name, trial.program, trial.label, start + 500, start + 1300))
    end = 100 + len(TRIALS) * 1900
    sequence.event(end, bytes((program_change, 0)))
    sequence.event(end + 150, bytes((program_change, TRIALS[-1].program - 1)))
    sequence.save(output, end + 650)
    with output.with_suffix(".tsv").open("w", newline="") as table:
        writer = csv.writer(table, delimiter="\t")
        writer.writerow(("patch", "program", "condition", "note_on_ms", "note_off_ms"))
        writer.writerows(rows)


def trace(research):
    rom = (research / "vl70m_swapped.bin").read_bytes()
    analysis = research / "analysis"
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    capture = capture_class(analysis)
    settings = list(patch_settings(rom))
    results = {}
    rows = []
    offsets = {VARIATION_PART: 68, DISTORTION_PART: 92, VARIATION_LEVEL: 63}
    for trial in TRIALS:
        part, effects = settings[trial.program - 1]
        cpu = capture(rom, ram, effects)
        for offset, value in enumerate(part):
            cpu.write(PART + offset, value, 1)
        if trial.reverb_off:
            cpu.write(PART + 0x13, 0, 1)
        if trial.edit:
            cpu.write(EFFECTS + offsets[trial.edit], trial.value, 1)
        cpu.execute()
        execute(cpu, 0x5090)
        execute(cpu, 0x536E)
        words = cpu.writes

        def gain(slots):
            return tuple(words[9, slot] for slot in slots)

        direct, reverb, variation, drive, returned = [
            gain(slots) for slots in (DIRECT, REVERB, VARIATION_INPUT, DISTORTION_INPUT, VARIATION_RETURN)
        ]
        results[trial.name, trial.label] = (direct, reverb, variation, drive, returned)
        rows.append((trial.name, trial.label, *("/".join(f"{code:02x}" for code in codes)
                                                for codes in (direct, reverb, variation, drive, returned))))

    silent = (255, 255)
    unity = (0, 0)
    for patch, expected in (("WarmBass", (silent, (255,), silent, (0,))),
                            ("ClavBass", (silent, (255,), unity, (255,))),
                            ("Comp Gtr", (silent, (255,), silent, (0,)))):
        for label in ("factory", "reverb-send-zero"):
            if results[patch, label][:4] != expected:
                raise ValueError(f"Unexpected native input routing for {patch}, {label}")
    if results["WarmBass", "variation-eq-only"][2:4] != (unity, (255,)):
        raise ValueError("WarmBass did not route to Variation EQ after disabling overdrive")
    if results["WarmBass", "overdrive-only"][2:4] != (silent, (0,)):
        raise ValueError("WarmBass did not keep the overdrive input after disabling Variation EQ")
    if results["ClavBass", "variation-drive-unassigned"][2:4] != (silent, (255,)):
        raise ValueError("ClavBass retained an insert input after disabling Variation drive")
    comp_gtr = results["Comp Gtr", "reverb-send-zero"]
    no_return = results["Comp Gtr", "variation-return-zero"]
    if comp_gtr[-1] != (13, 13) or no_return[-1] != silent or comp_gtr[:4] != no_return[:4]:
        raise ValueError("Comp Gtr's system amp simulator return did not mute independently")
    print("patch\tcondition\tdirect\treverb input\tVariation input\tdistortion input\tVariation return")
    for row in rows:
        print(*row, sep="\t")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="Local VL70-m reverse engineering checkout")
    parser.add_argument("output", type=Path, help="Destination .mid file, with a matching timing .tsv")
    parser.add_argument("--channel", type=int, choices=range(1, 17), default=1)
    parser.add_argument("--device", type=int, choices=range(1, 17), default=1)
    args = parser.parse_args()
    if args.output.suffix.lower() != ".mid":
        parser.error("Output filename must end with .mid")
    trace(args.research)
    generate(args.output, args.channel, args.device)


if __name__ == "__main__":
    main()

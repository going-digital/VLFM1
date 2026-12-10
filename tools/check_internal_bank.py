#!/usr/bin/env python3
"""Store, reload and edit all 64 Internal slots using the FM-1 panel simulator."""

import argparse
from pathlib import Path
import subprocess


def select(lsb, program, bank):
    return ["midi TRS B0 00 21", f"midi TRS B0 20 {lsb:02X}", f"midi TRS C0 {program:02X} 00",
            "wait 30", f"expect bank {bank}", f"expect program {program}"]


def copy_internal(slot):
    return ["tap SAVE", "turn SELECT 1", f"turn PRESET {slot}", "expect editor_destination 4",
            f"expect editor_slot {slot}", "tap SEL", "expect editor_phase 1", "tap SEL",
            "wait 40", "expect custom_save 1", "tap HOME"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("simulator", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--windlist", action="store_true")
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    lines = ["wait 100", "expect store_writes 0"]

    # Leave one occupied Custom slot before writing all seven Internal groups.
    lines += [*select(0, 0, 0), "tap SAVE", "tap SEL", "wait 40", "tap HOME",
              "expect custom_slots 1", "expect store_writes 1"]
    for i in range(64):
        source = (1, 89, 111)[i % 3]
        lines += [*select(0, source, 0), *copy_internal(i), f"expect program {i}"]

    lines += ["expect store_writes 65", "reboot", "wait 100", "expect custom_slots 1"]
    marks = [ord("V"), ord("S"), ord("A")]
    for i in range(64):
        lines += [*select(3, i, 4), f"expect name_first {marks[i % 3]}"]

    lines += ["midi TRS C0 40 00", "wait 30", "expect program 63",
              "tap EDIT", "turn SELECT 3", "tap SEL", "expect editor_value 0",
              "turn K1 5", "wait 30", "expect editor_value 5", "flash_fail 1",
              "tap SAVE", "wait 40", "expect custom_save 2", "flash_fail 0",
              "tap SAVE", "wait 40", "expect custom_save 1", "tap HOME",
              "reboot", "wait 100", *select(3, 63, 4), "tap EDIT", "turn SELECT 3",
              "tap SEL", "expect editor_value 5", "tap HOME", *select(3, 60, 4),
              "expect name_first 86", *select(2, 0, 2), "expect name_first 77"]
    # Internal -> Custom materializes the model and edits. Custom -> Internal links back to it.
    lines += [*select(3, 63, 4), "tap SAVE", "turn SELECT 1", "turn PRESET 1",
              "tap SEL", "wait 40", "expect custom_slots 3", "tap HOME",
              *select(2, 1, 2), "tap EDIT", "turn SELECT 3", "tap SEL", "expect editor_value 5",
              "tap HOME", *copy_internal(0), *select(3, 0, 4), "expect name_first 86",
              *select(3, 1, 4), "expect name_first 83", "reboot", "wait 100",
              *select(3, 0, 4), "expect name_first 86"]
    if args.windlist:
        lines += [*select(4, 0, 3), *select(4, 36, 3), *select(3, 36, 4)]
    lines += ["expect engine_failed 0", "flash_dump out:internal.bin"]
    script = args.output / "internal.panel"
    script.write_text("\n".join(lines) + "\n")
    subprocess.run([args.simulator.resolve(), script.resolve(), args.output.resolve()], check=True)


if __name__ == "__main__":
    main()

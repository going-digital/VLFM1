#!/usr/bin/env python3
"""Check the 64 original Internal setups and Yamaha SysEx in the FM-1 panel simulator."""

import argparse
from pathlib import Path
import subprocess

from convert_vl70m_rom import normalize_rom
from internal_factory import native_voices


def bulk(payload, slot, device=0):
    fields = bytes((1, 0x23, 0x40, 0, slot)) + payload
    return b"\xf0\x43" + bytes((device, 0x57)) + fields + bytes((-sum(fields) & 127, 0xF7))


def reply(slot, payload):
    return [f"sysex F04320574000{slot:02X}F7", "wait 25",
            f"expect_sysex {bulk(payload, slot).hex()}", "sysex_out"]


def recall(slot, payload):
    return ["midi TRS B0 00 21", "midi TRS B0 20 03", f"midi TRS C0 {slot:02X} 00", "wait 30",
            "expect bank 4", f"expect program {slot}", f"expect name_first {payload[0]}"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("simulator", type=Path)
    parser.add_argument("rom", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    _, rom = normalize_rom(args.rom.read_bytes())
    rows = list(native_voices(rom))
    args.output.mkdir(parents=True, exist_ok=True)
    lines = ["wait 100", "expect store_writes 0"]
    for slot, payload in enumerate(rows):
        lines += recall(slot, payload) + reply(slot, payload)
    lines += ["expect store_writes 0"]
    panel_edit = bytearray(rows[1])
    panel_edit[0x0E] += 1
    lines += [*recall(1, rows[1]), "tap EDIT", "turn SELECT 3", "tap SEL",
              f"expect editor_value {rows[1][0x0e] - 64}", "turn K1 1", "wait 30",
              "tap SAVE", "wait 40", "expect custom_save 1", "tap HOME", *reply(1, panel_edit)]

    changes = []
    for slot, payload in enumerate(rows):
        updated = bytes((ord("Z"),)) + payload[1:]
        changes.append(updated)
        lines += [f"sysex {bulk(updated, slot).hex()}", "wait 150"]
    lines += ["expect store_writes 65", "reboot", "wait 100"]
    for slot, payload in enumerate(changes):
        lines += recall(slot, payload) + reply(slot, payload)

    original = bytes((ord("A"),)) + changes[63][1:]
    corrupt = bytearray(bulk(original, 63))
    corrupt[-2] ^= 1
    model = bytearray(original)
    model[0x3B:0x3D] = bytes((2, 6))
    for invalid in (corrupt, bulk(bytes(model), 63), bulk(original, 64),
                    bulk(original, 63)[:-10] + b"\xf7"):
        lines += [f"sysex {invalid.hex()}", "wait 30"]
    lines += reply(63, changes[63])
    lines += ["flash_fail 1", f"sysex {bulk(original, 63).hex()}", "wait 150",
              "expect custom_save 2", "flash_fail 0", *reply(63, changes[63]),
              f"sysex {bulk(original, 63).hex()}", "wait 150", "expect custom_save 1",
              *reply(63, original), "expect engine_failed 0"]
    custom_model = bytearray(original)
    custom_model[0x3B:0x3D] = bytes((2, 0))
    lines += [f"sysex {bulk(custom_model, 63).hex()}", "wait 150", "expect custom_save 1", *reply(63, custom_model), *recall(63, custom_model)]
    lines += ["midi TRS B0 00 21", "midi TRS B0 20 00", "midi TRS C0 00 00", "wait 30",
              "tap SAVE", "tap SEL", "wait 40", "tap HOME", "expect custom_slots 1",
              f"sysex {bulk(custom_model, 63).hex()}", "wait 150", "expect custom_save 1",
              *reply(63, custom_model), *recall(63, custom_model)]
    script = args.output / "native.panel"
    script.write_text("\n".join(lines) + "\n")
    subprocess.run([args.simulator.resolve(), script.resolve(), args.output.resolve()], check=True)


if __name__ == "__main__":
    main()

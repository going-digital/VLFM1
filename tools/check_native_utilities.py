#!/usr/bin/env python3
"""Exercise the Yamaha voice and system utilities in the FM-1 panel simulator."""

import argparse
import json
from pathlib import Path
import subprocess

from convert_vl70m_rom import normalize_rom
from internal_factory import native_voices
from pack_factory import BANK_START, PATCH_BYTES

ROOT = Path(__file__).resolve().parents[1]
BLOCKS = json.loads((ROOT / "docs/midi-bank-layout.json").read_text())


def frame(address, data, model=0x57):
    body = bytes((len(data) >> 7, len(data) & 127, *address)) + data
    return bytes((0xF0, 0x43, 0, model)) + body + bytes((-sum(body) & 127, 0xF7))


def request(address, data, model=0x57):
    command = bytes((0xF0, 0x43, 0x20, model, *address, 0xF7))
    return [f"sysex {command.hex()}", "wait 115",
            f"expect_sysex {frame(address, data, model).hex()}", "sysex_out"]


def send(address, data, model=0x57):
    return [f"sysex {frame(address, data, model).hex()}", "wait 130"]


def recall(bank, program):
    return ["midi TRS B0 00 21", f"midi TRS B0 20 {bank:02x}",
            f"midi TRS C0 {program:02x} 00", "wait 60"]


def initialize(factory):
    return ["tap HOME", "tap GLO", "tap GLO", "turn SELECT -1", "tap SEL",
            *(["turn SELECT 1"] if factory else []), "tap SEL", "tap SEL", "wait 130"]


def run(host, output, name, lines):
    panel = output / f"{name}.panel"
    panel.write_text("\n".join(lines) + "\n")
    result = subprocess.run([host, panel, output], cwd=output, text=True, stdout=subprocess.PIPE)
    (output / f"{name}.log").write_text(result.stdout)
    if result.returncode:
        raise ValueError("\n".join(line for line in result.stdout.splitlines() if "FAIL" in line))


def check_utility(host, output, rom):
    default = bytes((0, 4, 0, 0, 127, 0, 64, 2, 0, 0, 0, 0, 64, 0, 0, 0, 0, 48, 80, 42, 27, 80, 37, 101))
    changed = bytes((0, 6, 3, 4, 101, 0, 76, 3, 0, 6, 9, 1, 70, 1, 1, 1, 0, 66, 71, 5, 37, 46, 74, 91))
    xg = bytes((0, 0, 0, 0, 59, 0, 88))
    system = (0, 0, 0)
    rows = []
    lines = ["wait 100", "expect store_writes 0"]
    for slot in range(6):
        bank, program = rom[0x4941C + 2 * slot:0x4941E + 2 * slot]
        at = BANK_START + (128 * bank + program) * PATCH_BYTES
        record = rom[at:at + PATCH_BYTES]
        rows.append(record)
        lines += [*recall(2, slot), "expect bank 2", f"expect program {slot}", f"expect name_first {record[0]}",
                  *request((0x30, 0, slot), record[:163]), *request((0x31, 0, slot), record[163:])]
    saved = b"Y" + rows[0][1:163]
    factory = next(native_voices(rom))
    overlay = b"R" + factory[1:]
    internal = (0x40, 0, 0)
    common, element = (0x30, 0, 0), (0x31, 0, 0)
    lines += ["expect store_writes 0", *request(system, default), *send(system, changed), *request(system, changed),
              *send(system, xg, 0x4C), *request(system, xg + changed[7:]), *request(system, xg, 0x4C),
              "tap GLO", "tap SAVE", "wait 70", "tap HOME", "reboot", "wait 100", *request(system, xg + changed[7:]),
              *send(common, saved), *send(element, rows[0][163:]), *request(common, saved),
              *send(internal, overlay), *request(internal, overlay),
              *initialize(False), *request(system, default), *request(internal, overlay), *request(common, saved),
              "flash_fail 1", *initialize(True), "flash_fail 0", *request(internal, overlay), *request(common, saved),
              *initialize(True), "expect bank 0", "expect program 0", *request(common, rows[0][:163]),
              *request(internal, factory), "reboot", "wait 80", *request(system, default), *request(internal, factory),
              *request(element, rows[0][163:]), "expect engine_failed 0"]
    run(host, output, "system-and-custom", lines)


def check_current(host, output):
    filename = "current.syx"
    (output / filename).unlink(missing_ok=True)
    run(host, output, "current-dump", [
        "wait 100", *recall(0, 1), f"sysex_log {filename}", "tap HOME", "tap GLO", "tap GLO",
        "turn SELECT -2", "tap SEL", "turn SELECT 1", "tap SEL", "wait 3200", "sysex_log off",
    ])
    image = (output / filename).read_bytes()
    parts = []
    offset = 0
    for block in BLOCKS:
        size = block["size"]
        payload = image[offset + 9:offset + 9 + size]
        message = frame(block["address"], payload)
        if image[offset:offset + len(message)] != message:
            raise ValueError(f"Invalid panel CURRENT output at {block['address']}")
        parts.append(payload)
        offset += len(message)
    if offset != len(image):
        raise ValueError("Extra data in the CURRENT dump")
    parts[0] = b"R" + parts[0][1:]
    lines = ["wait 100", *send(BLOCKS[0]["address"], parts[0]), "expect name_first 77"]
    for block, payload in zip(BLOCKS[1:], parts[1:]):
        lines += send(block["address"], payload)
    lines += ["expect name_first 82", "expect program 0"]
    for block, payload in zip(BLOCKS, parts):
        lines += request(block["address"], payload)
    invalid = bytearray(parts[-1])
    invalid[0x42:0x44] = b"\x7f\x00"
    rejected = [b"X" + parts[0][1:], *parts[1:-1], bytes(invalid)]
    for block, payload in zip(BLOCKS, rejected):
        lines += send(block["address"], payload)
    lines += ["expect name_first 82", "midi TRS B0 02 70", "midi TRS 90 3C 60", "wait 120",
              "expect peak_db_min -80", "expect engine_failed 0"]
    run(host, output, "current-import", lines)


def check_xg(host, output):
    replies = output / "vl-xg.syx"
    replies.unlink(missing_ok=True)
    lines = [
        "wait 100", "sysex_log vl-xg.syx", "sysex F043104C00007E00F7", "sysex F043104C09040001F7",
        "sysex F043104C0804084CF7", "sysex F043104C08050858F7", "wait 40", "expect channel 4",
        "sysex F0432057080000F7", "wait 125",
        "midi TRS B4 00 51", "midi TRS B4 20 70", "midi TRS C4 15 00", "wait 35",
        "sysex F0432057080000F7", "wait 125",
        "expect bank 1", "expect program 117", "midi TRS 90 3C 60", "wait 35", "expect note 128",
        "midi TRS B4 02 70", "midi TRS 94 3C 60", "wait 35", "expect note 60",
        "midi TRS C4 00 00", "wait 35", "expect note 128", "expect name_first 83",
        "midi TRS 94 3C 60", "wait 35", "expect note 128",
        "midi TRS C4 15 00", "wait 35", "midi TRS 94 3C 60", "wait 35", "expect note 60",
        "sysex F043104C09040000F7", "wait 35", "expect channel 17", "expect note 128",
        "sysex F043105700007E01F7", "wait 40", "expect channel 0", "sysex_log off", "expect engine_failed 0",
    ]
    run(host, output, "vl-xg", lines)
    blocks = replies.read_bytes().split(b"\xf7")
    if len(blocks) != 3 or any(block[:9] != bytes.fromhex("f04300570029080000") or
                               block[13] != 4 or block[17] != 76 for block in blocks[:2]):
        raise ValueError("VL-XG recall changed the selected part's channel or note shift")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("simulator", type=Path)
    parser.add_argument("rom", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    host, output = args.simulator.resolve(), args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    _, rom = normalize_rom(args.rom.read_bytes())
    check_utility(host, output, rom)
    check_current(host, output)
    check_xg(host, output)
    print("Factory Custom, native backups, both reset commands and VL-XG routing passed.")


if __name__ == "__main__":
    main()

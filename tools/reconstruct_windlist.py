#!/usr/bin/env python3
"""Overlay the published Best of the Windlist voices on a stock VL70-m ROM."""

import argparse
from hashlib import sha256
from html.parser import HTMLParser
import json
from pathlib import Path
import re

from convert_vl70m_rom import normalize_rom
from pack_factory import BANK_START, PATCH_BYTES, ROM_HASH


class ProgramList(HTMLParser):
    """Read the program numbers and display names from Norton's PROM table."""

    def __init__(self):
        super().__init__()
        self.cell = None
        self.bank = None
        self.positions = []

    def handle_starttag(self, tag, attrs):
        if tag in ("td", "th"):
            self.cell = []

    def handle_data(self, data):
        if self.cell is not None:
            self.cell.append(data)

    def handle_endtag(self, tag):
        if tag not in ("td", "th") or self.cell is None:
            return
        text = " ".join("".join(self.cell).split())
        self.cell = None
        bank = re.match(r"Preset Bank ([12]): new voices\b", text)
        if bank:
            self.bank = int(bank[1])
        elif tag == "td" and self.bank is not None:
            voice = re.fullmatch(r"(\d+) (.+)", text)
            if voice:
                program, name = int(voice[1]), voice[2]
                if not 1 <= program <= 128:
                    raise ValueError(f"Invalid published program number {program}")
                self.positions.append((self.bank, program, name))


def library_voices(data):
    # Visual Editor LM 0268 header and directory. Each native voice is one
    # contiguous Common record followed by the Element record, as in the ROM.
    directory, voice_start = 0x400, 0xC00
    if len(data) < voice_start or data[:8] != b"LM  0268":
        raise ValueError("Expected a Yamaha VL Visual Editor LM 0268 library")
    count = int.from_bytes(data[0x32:0x34], "big")
    if not count or directory + count * 8 > voice_start or len(data) != voice_start + count * PATCH_BYTES:
        raise ValueError("Library voice count does not match its directory and payload")
    records = {}
    for index in range(count):
        offset = voice_start + index * PATCH_BYTES
        record = data[offset:offset + PATCH_BYTES]
        name = record[:8].decode("ascii").strip()
        start = directory + index * 8
        if not name or name in records or record[:8] != data[start:start + 8]:
            raise ValueError(f"Invalid or ambiguous voice name in library entry {index + 1}")
        records[name] = record
    return records


def reconstruct(stock, library, published):
    _, stock = normalize_rom(stock)
    if sha256(stock).hexdigest() != ROM_HASH:
        raise ValueError("Reconstruction needs the original Yamaha factory preset bank")
    records = library_voices(library)
    program_list = ProgramList()
    program_list.feed(published)
    positions = program_list.positions
    if len(records) != 37 or sum(bank == 1 for bank, _, _ in positions) != 36:
        raise ValueError("Expected the published Windlist release with 36 Preset 1 voices and one Preset 2 voice")
    if (len(positions) != len(records) or {name for _, _, name in positions} != records.keys()
            or len({(bank, program) for bank, program, _ in positions}) != len(records)):
        raise ValueError("Published positions do not map every library voice to a unique slot")
    image = bytearray(stock)
    manifest = []
    for bank, program, name in positions:
        offset = BANK_START + (128 * (bank - 1) + program - 1) * PATCH_BYTES
        original = stock[offset:offset + 8].decode("ascii").rstrip()
        record = records[name]
        image[offset:offset + PATCH_BYTES] = record
        manifest.append(dict(bank=bank, program=program, voice=name, previous=original,
                             record_sha256=sha256(record).hexdigest()))
    return image, manifest


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("stock", type=Path, help="Original Yamaha VL70-m ROM dump in either byte order")
    parser.add_argument("library", type=Path, help="Norton Music's BEST-OF.LIB")
    parser.add_argument("positions", type=Path, help="Local copy of Norton's VL70-m.html program list")
    parser.add_argument("output", type=Path, help="CPU-order ROM with the Windlist overlay")
    parser.add_argument("--manifest", type=Path, help="Write the replacement program list as JSON")
    args = parser.parse_args()
    try:
        image, programs = reconstruct(args.stock.read_bytes(), args.library.read_bytes(),
                                      args.positions.read_text(encoding="latin-1"))
        with args.output.open("xb") as output:
            output.write(image)
        if args.manifest:
            with args.manifest.open("x", encoding="utf-8") as output:
                json.dump(programs, output, indent=2)
                output.write("\n")
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    print(f"Reconstructed {len(programs)} published Windlist replacements")


if __name__ == "__main__":
    main()

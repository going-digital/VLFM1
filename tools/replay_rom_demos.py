#!/usr/bin/env python3
"""Replay all ten VL70-m ROM MIDI demos through an FM-1 panel simulator."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import json
from pathlib import Path
import subprocess
import wave

from check_custom_voice import bulk_frame
from pack_factory import preset_tables


def demo_events(source):
    with source.open() as stream:
        return [(int(row["tick"]), bytes.fromhex(row["message"]))
                for row in csv.DictReader(stream, delimiter="\t")]


def demo_voice(source, events, captures, tables):
    wire = next((m[9:-2] for _, m in events if m[:4] == bytes.fromhex("f0430057")
                 and m[6:9] == b"\x20\0\0"), None)
    if wire is None:
        return None
    snapshot = min((captures / source.stem).glob("ram_*.bin"), key=lambda p: int(p.stem.split("_")[1]))
    ram = snapshot.read_bytes()
    common = bytes(ram[0x4D9D+i] for i in tables[137:152])
    common += bytes(ram[0x4D14+i] for i in tables[152:202])
    common += bytes(ram[0x5410+i] for i in tables[202:300])
    element = ram[0x4DAC:0x4DAC+0x56B]
    if wire != element or len(common) != 0xA3:
        raise ValueError(f"Unexpected first-note voice snapshot for {source.stem}")
    return common, element


def demo_message(message):
    return message[0] != 0xf0 or (message[4:7] != b"\0\0\x7e" and message[2] != 0)


def demo_script(source, captures, tables):
    events = demo_events(source)
    expect = []
    commands = ["wait 100", "master 4096"]
    voice = demo_voice(source, events, captures, tables)
    custom = voice is not None
    if custom:
        commands.extend(f"sysex {bulk_frame(region, 0, payload).hex()}"
                        for region, payload in zip((0x30, 0x31), voice))
        commands += ["wait 100", "expect custom_slots 1", "midi TRS B0 00 21",
                     "midi TRS B0 20 02", "midi TRS C0 00 00", "wait 30"]
        expect = ["expect bank 2", "expect program 0"]

    commands.append(f"wav {source.stem}.wav")
    elapsed, sent, edits = 0, 0, 0
    notes = []
    for tick, message in events:
        if not demo_message(message):
            continue  # VOICE mode is already active; Custom snapshot supplies bulk settings.
        if message[0] == 0xF0:
            command, cost = "sysex " + message.hex(), 1
            edits += 1
        else:
            command = "midi TRS " + message.ljust(3, b"\0").hex(" ")
            cost = 2
            sent += 1
            if message[0] in (0x80, 0x90):
                notes.append((tick, *message))
        when = round(tick * 1000 / 96)
        if when > elapsed:
            commands.append(f"wait {when - elapsed}")
        elapsed = max(elapsed, when) + cost
        commands.append(command)
    commands += ["wait 1300", "wavstop", *expect, "expect note 128", "expect engine_failed 0"]
    return "\n".join(commands) + "\n", {"demo": source.stem, "custom": custom, "channel_messages": sent,
                                         "short_edits_sent": edits, "notes": notes}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path)
    parser.add_argument("simulator", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    tables = preset_tables((args.research / "vl70m_swapped.bin").read_bytes())
    emulation = args.research / "analysis/emulation"
    sources = sorted((emulation / "demos").glob("[0-9][0-9]_*.tsv"))
    if len(sources) != 10:
        parser.error("Expected ten ROM demo MIDI streams")
    args.output.mkdir(parents=True, exist_ok=True)

    def render(source):
        script, entry = demo_script(source, emulation / "all_demos", tables)
        folder = args.output / source.stem
        folder.mkdir(exist_ok=True)
        panel = folder / "replay.txt"
        panel.write_text(script)
        with (folder / "host.log").open("w") as log:
            subprocess.run([args.simulator.resolve(), panel, folder], stdout=log, stderr=subprocess.STDOUT, check=True)
        with wave.open(str(folder / (source.stem + ".wav")), "rb") as audio:
            if audio.getnchannels() != 2 or audio.getnframes() == 0:
                raise ValueError(f"{source.stem} failed to record stereo PCM")
            entry["duration"] = audio.getnframes() / audio.getframerate()
        return entry

    with ThreadPoolExecutor(max_workers=3) as renders:
        entries = list(renders.map(render, sources))
    (args.output / "manifest.json").write_text(json.dumps(entries, indent=2) + "\n")
    print(f"Rendered {len(entries)} ROM demos, including {sum(e['custom'] for e in entries)} Custom voices.")


if __name__ == "__main__":
    main()

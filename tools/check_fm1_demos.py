#!/usr/bin/env python3
"""Play every onboard FM-1 demo through its panel controls."""

import argparse
from concurrent.futures import ThreadPoolExecutor
import json
from pathlib import Path
import subprocess

from check_custom_voice import BLOCK_SIZES, bulk_frame
from pack_factory import factory_records
from fm1_demo_assets import pack_demo
from replay_rom_demos import demo_events


def play(simulator, output, song, index):
    directory = output / song.stem
    directory.mkdir(parents=True)
    _, count, ticks = pack_demo(demo_events(song))
    start = ["tap SEQ", "wait 30", "expect demo_playing 0", f"turn SELECT {index}",
             "wait 30", f"expect demo_index {index}", "wav onboard.wav", "tap PLAY", "wait 30"]
    lines = ["wait 100", "master 4096", "midi TRS B0 20 01", "midi TRS C0 0F 00",
             "wait 40", "expect bank 1", "expect program 15",
             "tap GLO", "turn SELECT 1", "turn K1 1", "wait 30",
             "turn SELECT 2", "turn K1 1", "wait 30",
             "tap HOME", "wait 30", *start, "expect demo_playing 1",
             f"wait {(ticks * 1000 + 95) // 96 + 1450}", "wavstop",
             "expect demo_playing 0", "expect note 128", "expect engine_failed 0",
             "expect peak_db_min -65", "expect bank 1", "expect program 15",
             "expect breath_cc 11", "expect wx_expand 1", "expect custom_slots 0",
             "expect store_writes 0", "tap HOME", "wait 30"]
    script = directory / "onboard.panel.txt"
    script.write_text("\n".join(lines) + "\n")
    with (directory / "host.log").open("w") as log:
        subprocess.run([simulator, script, directory], stdout=log, stderr=subprocess.STDOUT, check=True)
    return {"song": song.stem, "events": count, "last_tick": ticks, "wav": f"{song.stem}/onboard.wav"}


def check_custom_restore(simulator, output, rom):
    folder = output / "custom-restore"
    folder.mkdir()
    record = next(factory_records(rom))
    common_size = BLOCK_SIZES[0x30]
    frames = (bulk_frame(0x30, 5, record[:common_size]),
              bulk_frame(0x31, 5, record[common_size:]))
    lines = ["wait 100", *(f"sysex {frame.hex()}" for frame in frames),
             "wait 100", "expect custom_slots 32", "expect store_writes 1",
             "midi TRS B0 00 21", "midi TRS B0 20 02", "midi TRS C0 05 00",
             "wait 40", "expect bank 2", "expect program 5",
             "tap SEQ", "wait 30", "turn SELECT 1",
             "tap PLAY", "wait 20", "expect demo_playing 1",
             "midi TRS B0 20 00", "midi TRS C0 7F 00", "wait 400",
             "expect demo_playing 1", "tap HOME", "wait 40", "expect demo_playing 0",
             "expect engine_failed 0", "expect bank 2", "expect program 5",
             "expect custom_slots 32", "expect store_writes 1",
             "midi TRS 90 3C 60", "wait 40", "expect note 60", "midi TRS 80 3C 00"]
    script = folder / "stop.panel.txt"
    script.write_text("\n".join(lines) + "\n")
    with (folder / "host.log").open("w") as log:
        subprocess.run([simulator, script, folder], stdout=log, stderr=subprocess.STDOUT, check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path)
    parser.add_argument("simulator", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    songs = sorted((args.research / "analysis/emulation/demos").glob("[0-9][0-9]_*.tsv"))
    if len(songs) != 10:
        parser.error("Expected ten demo streams")
    output = args.output.resolve()
    simulator = args.simulator.resolve()
    with ThreadPoolExecutor(4) as executor:
        tests = [executor.submit(play, simulator, output, song, index) for index, song in enumerate(songs)]
        results = [test.result() for test in tests]
    check_custom_restore(simulator, output, (args.research / "vl70m_swapped.bin").read_bytes())
    (output / "manifest.json").write_text(json.dumps(results, indent=2) + "\n")
    print("All ten songs played from the panel and restored the previous voice and wind settings.")


if __name__ == "__main__":
    main()

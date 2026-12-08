#!/usr/bin/env python3
"""Measure settled dry, wet and idle levels in a recorded VL70-m probe."""

import argparse
import csv
from math import log10, sqrt
from pathlib import Path
from struct import iter_unpack
import sys
import wave


def pcm_frames(data, width):
    if width == 3:
        for i in range(0, len(data), 6):
            yield tuple(int.from_bytes(data[i + j:i + j + 3], "little", signed=True) for j in (0, 3))
    else:
        yield from iter_unpack({2: "<hh", 4: "<ii"}[width], data)


def dbfs(value, full_scale):
    return f"{20 * log10(value / full_scale):.2f}" if value else "-inf"


def measure_window(audio, start_ms, stop_ms):
    width = audio.getsampwidth()
    rate = audio.getframerate()
    start = round(rate * start_ms / 1000)
    count = round(rate * stop_ms / 1000) - start
    if start < 0 or count < 1 or start + count > audio.getnframes():
        raise ValueError(f"Recording does not cover the analysis interval {start_ms}–{stop_ms} ms")
    audio.setpos(start)
    scale = 1 << (8 * width - 1)
    sums = [0, 0]
    squares = [0, 0]
    peak = [0, 0]
    clipped = 0
    for frame in pcm_frames(audio.readframes(count), width):
        for channel, value in enumerate(frame):
            sums[channel] += value
            squares[channel] += value * value
            magnitude = abs(value)
            peak[channel] = max(peak[channel], magnitude)
            clipped += value == -scale or value == scale - 1
    rms = [sqrt(max(0.0, (n * count - s * s) / (count * count))) for n, s in zip(squares, sums)]
    return (*[dbfs(level, scale) for level in (*rms, *peak)], clipped)


def windows(row):
    begin, end = int(row["note_on_ms"]), int(row["note_off_ms"])
    # The final 120 ms before each change leave time for the voice and MEG to settle.
    yield "idle", begin - 150, begin - 30
    if row.get("wet_switch_ms"):
        wet = int(row["wet_switch_ms"])
        yield "dry", wet - 150, wet - 30
        yield "wet", end - 150, end - 30
    else:
        yield "held", end - 150, end - 30


def measure(recording, timings, offset_ms, output):
    with wave.open(str(recording), "rb") as audio, timings.open(newline="") as table:
        if audio.getnchannels() != 2 or audio.getsampwidth() not in (2, 3, 4):
            raise ValueError("Expected stereo 16-, 24- or 32-bit integer PCM")
        rows = csv.DictReader(table, delimiter="\t")
        if not rows.fieldnames or not {"note_on_ms", "note_off_ms"}.issubset(rows.fieldnames):
            raise ValueError("Expected the timing TSV from one of the insert probes")
        report = csv.writer(output, delimiter="\t", lineterminator="\n")
        report.writerow((*rows.fieldnames, "window", "rms_left_dbfs", "rms_right_dbfs",
                         "peak_left_dbfs", "peak_right_dbfs", "full_scale_samples"))
        for row in rows:
            for region, start, stop in windows(row):
                report.writerow((*row.values(), region, *measure_window(audio, start + offset_ms, stop + offset_ms)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recording", type=Path, help="Unprocessed stereo PCM WAV")
    parser.add_argument("timings", type=Path, help="TSV generated alongside the probe MIDI")
    parser.add_argument("--start-ms", required=True, type=float, help="Position of MIDI time zero in the WAV")
    args = parser.parse_args()
    try:
        measure(args.recording, args.timings, args.start_ms, sys.stdout)
    except (ValueError, wave.Error) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()

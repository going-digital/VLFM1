#!/usr/bin/env python3
"""Estimate stationary Flanger delay from the VL70-m stereo split probe."""

import argparse
import csv
from itertools import accumulate
from math import isfinite, sqrt
from operator import mul
from pathlib import Path
import sys
import wave

from measure_vl70m_insert_probe import dbfs, pcm_frames


def lag_curve(dry, wet, margin):
    # First differences suppress DC and emphasize the attack and upper harmonics.
    dry = [b - a for a, b in zip(dry, dry[1:])]
    wet = [b - a for a, b in zip(wet, wet[1:])]
    dry = dry[margin:-margin]
    count = len(dry)
    energy = sum(map(mul, dry, dry))
    accumulated = list(accumulate((sample * sample for sample in wet), initial=0))
    scores = []
    for i in range(2 * margin + 1):
        wet_energy = accumulated[i + count] - accumulated[i]
        scale = sqrt(energy * wet_energy)
        score = sum(map(mul, dry, wet[i:i + count])) / scale if scale else 0
        scores.append(score)
    return scores


def estimate(scores, margin, rate):
    best = max(range(len(scores)), key=lambda i: abs(scores[i]))
    if scores[best] == 0:
        return ("", "", "", "", "", "", "silent")

    lag = best - margin
    edge = best == 0 or best == len(scores) - 1
    if not edge:
        before, peak, after = map(abs, scores[best - 1:best + 2])
        curvature = before + after - 2 * peak
        if curvature < 0:
            lag += (before - after) / (2 * curvature)

    # Exclude neighbors of the winning peak when reporting the strongest alternative.
    separation = max(1, round(rate * 0.00012))
    other_peaks = (i for i, score in enumerate(scores)
                   if abs(i - best) > separation and
                   (i == 0 or abs(score) >= abs(scores[i - 1])) and
                   (i + 1 == len(scores) or abs(score) >= abs(scores[i + 1])))
    runner_up = max(other_peaks, key=lambda i: abs(scores[i]), default=None)
    alternative = ("", "") if runner_up is None else (
        f"{(runner_up - margin) * 1000 / rate:.6f}", f"{scores[runner_up]:.5f}")
    return (f"{lag * 1000 / rate:.6f}", f"{lag * 44100 / rate:.3f}", f"{scores[best]:.5f}",
            f"{scores[margin]:.5f}", *alternative, "search_edge" if edge else "measured")


def read_split_window(audio, dry_channel, start_ms, stop_ms, max_lag_ms):
    rate = audio.getframerate()
    margin = max(1, round(rate * max_lag_ms / 1000))
    start = round(rate * start_ms / 1000) - margin
    count = round(rate * stop_ms / 1000) - start + margin + 1
    if start < 0 or count <= 2 * margin + 1 or start + count > audio.getnframes():
        raise ValueError(f"Recording does not cover the analysis interval {start_ms:g}–{stop_ms:g} ms")
    audio.setpos(start)
    width = audio.getsampwidth()
    left, right = zip(*pcm_frames(audio.readframes(count), width))
    dry, wet = (left, right) if dry_channel == 0 else (right, left)
    scale = 1 << (8 * width - 1)
    levels = []
    clipped = 0
    for channel in (dry, wet):
        window = channel[margin:-margin]
        mean = sum(window) / len(window)
        rms = sqrt(sum((sample - mean) ** 2 for sample in window) / len(window))
        levels.append(dbfs(rms, scale))
        clipped += sum(sample in (-scale, scale - 1) for sample in channel)
    return dry, wet, margin, (*levels, clipped)


def measure_window(audio, dry_channel, start_ms, stop_ms, max_lag_ms):
    dry, wet, margin, levels = read_split_window(audio, dry_channel, start_ms, stop_ms, max_lag_ms)
    return (*levels, *estimate(lag_curve(dry, wet, margin), margin, audio.getframerate()))


def measure(recording, timings, offset_ms, max_lag_ms, output):
    with wave.open(str(recording), "rb") as audio, timings.open(newline="") as table:
        if audio.getnchannels() != 2 or audio.getsampwidth() not in (2, 3, 4):
            raise ValueError("Expected stereo 16-, 24- or 32-bit integer PCM")
        rows = csv.DictReader(table, delimiter="\t")
        fields = {"case", "note_on_ms", "note_off_ms", "note", "dry", "part_pan", "chorus_pan",
                  "rate", "depth", "feedback", "delay_offset"}
        if not rows.fieldnames or not fields.issubset(rows.fieldnames):
            raise ValueError("Expected a timing TSV from probe_vl70m_flanger.py")
        report = csv.writer(output, delimiter="\t", lineterminator="\n")
        report.writerow(("case", "note", "delay_offset", "window", "dry_channel", "dry_dbfs", "wet_dbfs",
                         "full_scale_samples", "wet_lag_ms", "equivalent_44100_samples", "correlation",
                         "zero_lag_correlation", "next_peak_lag_ms", "next_peak_correlation", "status"))
        found = False
        for row in rows:
            if not row["case"].startswith("split-dry-"):
                continue
            pans = int(row["part_pan"]), int(row["chorus_pan"])
            if (pans not in ((1, 127), (127, 1)) or int(row["dry"]) != 127 or
                    (int(row["rate"]), int(row["depth"]), int(row["feedback"])) != (0, 0, 64)):
                raise ValueError(f"{row['case']} must use opposite pans and stationary, zero-feedback Flanger")
            found = True
            dry_channel = int(pans[0] == 127)
            begin, end = int(row["note_on_ms"]) + offset_ms, int(row["note_off_ms"]) + offset_ms
            for region, start, stop in (("attack", begin, begin + 160), ("held", end - 250, end - 90)):
                report.writerow((row["case"], row["note"], row["delay_offset"], region, "LR"[dry_channel],
                                 *measure_window(audio, dry_channel, start, stop, max_lag_ms)))
        if not found:
            raise ValueError("No stationary split-channel cases in the timing TSV")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("recording", type=Path, help="Unprocessed stereo PCM WAV")
    parser.add_argument("timings", type=Path, help="TSV generated alongside the probe MIDI")
    parser.add_argument("--start-ms", required=True, type=float, help="Position of MIDI time zero in the WAV")
    parser.add_argument("--max-lag-ms", type=float, default=8, help="Search in both directions up to this lag")
    args = parser.parse_args()
    if not isfinite(args.start_ms) or not isfinite(args.max_lag_ms) or args.max_lag_ms <= 0:
        parser.error("Use a finite start offset and a finite positive search limit.")
    try:
        measure(args.recording, args.timings, args.start_ms, args.max_lag_ms, sys.stdout)
    except (OSError, ValueError, wave.Error) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()

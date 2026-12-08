#!/usr/bin/env python3
"""Compare the wind phrases captured by two C synth builds."""

import argparse
import csv
from pathlib import Path

import numpy as np

from pack_factory import PATCH_COUNT, factory_records


FRAMES = 24576
WINDOW = 4096
HOP = WINDOW // 2


def read_audio(path):
    words = np.fromfile(path, dtype="<f4")
    if words.size != PATCH_COUNT * FRAMES or not np.isfinite(words).all():
        raise ValueError(f"Expected {PATCH_COUNT} finite {FRAMES}-sample phrases in {path}")
    return words.reshape(PATCH_COUNT, FRAMES)


def compare(reference, candidate):
    windows = [np.lib.stride_tricks.sliding_window_view(s, WINDOW)[::HOP].astype("f8")
               for s in (reference, candidate)]
    reference_rms, candidate_rms = (np.sqrt(np.mean(s * s, axis=1)) for s in windows)
    active = reference_rms > max(float(reference_rms.max()) * 0.02, 0.0001)
    if not active.any():
        return 0, "", "", ""
    window = np.hanning(WINDOW)
    first, second = (np.abs(np.fft.rfft(s[active] * window)) for s in windows)
    denominator = np.linalg.norm(first, axis=1) * np.linalg.norm(second, axis=1)
    similarity = np.divide(np.sum(first * second, axis=1), denominator,
                           out=np.zeros(denominator.shape), where=denominator != 0)
    level_difference = np.abs(20 * np.log10(
        np.maximum(candidate_rms[active], 1e-12) / reference_rms[active]))
    return len(similarity), float(np.median(similarity)), float(similarity.min()), float(level_difference.max())


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("rom", type=Path, help="Supported byte-swapped VL70-m ROM")
    parser.add_argument("reference", type=Path, help="Reference --check-bank capture.f32")
    parser.add_argument("candidate", type=Path, help="Candidate --check-bank capture.f32")
    parser.add_argument("output", type=Path, help="Per-patch CSV")
    args = parser.parse_args()
    try:
        records = list(factory_records(args.rom.read_bytes()))
        reference = read_audio(args.reference)
        candidate = read_audio(args.candidate)
    except (OSError, ValueError) as error:
        parser.exit(1, f"{error}\n")
    with args.output.open("w", newline="") as report:
        writer = csv.writer(report)
        writer.writerow(["bank", "program", "name", "audible_windows", "median_spectral_similarity",
                         "min_spectral_similarity", "max_level_difference_db"])
        for patch, record in enumerate(records):
            name = record[:8].decode("ascii", errors="replace").strip("\0 ")
            writer.writerow((patch // 128 + 1, patch % 128 + 1, name,
                             *compare(reference[patch], candidate[patch])))


if __name__ == "__main__":
    main()

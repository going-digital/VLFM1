#!/usr/bin/env python3
"""Compare two FM-1 demo replays with the public VL70-m recordings.

Requires FFmpeg, NumPy and SciPy. The same time alignment is applied to both
FM-1 replays for each reference. Very large negative differences indicate
silence at the PCM floor.
"""

import argparse
import csv
import json
from pathlib import Path
import subprocess

import numpy as np
from scipy.io import wavfile
from scipy.signal import resample_poly, stft


RATE = 24000
PCM_SCALE = 32768
# First-note times from aligning the ROM MIDI onsets to each public recording.
FIRST_NOTES = {
    "VazyeusoqIE": [2.17, 35.923, 76.832, 136.31, 196.133, 237.334, 263.367, 286.373, 308.023, 324.013],
    "ShvfnDLZfA0": [9.694, 43.45, 84.357, 143.838, 203.664, 244.868, 270.9, 293.907, 315.556, 331.549],
}


def decode(path):
    pcm = subprocess.check_output([
        "ffmpeg", "-v", "error", "-i", path, "-ar", str(RATE), "-ac", "2", "-f", "s16le", "-",
    ])
    return np.frombuffer(pcm, "<i2").reshape(-1, 2)


def energy_tracks(sound):
    frequencies, times, bins = stft(sound, fs=RATE, nperseg=1200, noverlap=960, nfft=2048, axis=0)
    power = np.mean(np.abs(bins) ** 2, axis=1)
    side = np.abs((bins[:, 0] - bins[:, 1]) / 2) ** 2
    upper_mid = (frequencies >= 2560) & (frequencies < 5120)
    return times, np.array([power.sum(axis=0), power[upper_mid].sum(axis=0), side.sum(axis=0)])


def decibels(power):
    return 10 * np.log10(np.maximum(power, 1e-20))


def differences(candidate, reference, active, tail):
    actual = candidate[:, active].sum(axis=1)
    expected = reference[:, active].sum(axis=1)
    relative = decibels(actual / actual[0]) - decibels(expected / expected[0])
    envelope = decibels(candidate[0, active]) - decibels(reference[0, active])
    tail_actual = decibels(candidate[0, tail].mean() / candidate[0, active].mean())
    tail_expected = decibels(reference[0, tail].mean() / reference[0, active].mean())
    return relative[1], relative[2], np.median(np.abs(envelope - np.median(envelope))), tail_actual - tail_expected


def crop(source, start_seconds, length):
    begin = round(start_seconds * RATE)
    end = begin + length
    return np.pad(source[max(0, begin):end], ((max(0, -begin), max(0, end - len(source))), (0, 0)))


def align(reference, baseline, playing, frames):
    active = playing & (baseline[0] > baseline[0].max() * 1e-4)
    envelope = decibels(baseline[0, active])

    def correlation(lag):
        trial = reference[0, lag:lag + frames][active]
        audible = np.maximum(decibels(trial), decibels(trial.max()) - 45)
        return np.corrcoef(envelope, audible)[0, 1]

    # The reference window has 150 ms of lead-in. Refine the onset match
    # within 100 ms either side, in 10 ms frames.
    lag = max(range(5, 26), key=correlation)
    return reference[:, lag:lag + frames], (lag - 15) * 10


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path, help="Baseline output from replay_rom_demos.py")
    parser.add_argument("candidate", type=Path, help="Candidate output from replay_rom_demos.py")
    parser.add_argument("reference_a", type=Path, metavar="VazyeusoqIE", help="Local audio of the first Yamaha upload")
    parser.add_argument("reference_b", type=Path, metavar="ShvfnDLZfA0", help="Local audio of the second Yamaha upload")
    parser.add_argument("output", type=Path, help="Output comparison TSV")
    args = parser.parse_args()
    demos = json.loads((args.candidate / "manifest.json").read_text())
    if demos != json.loads((args.baseline / "manifest.json").read_text()) or len(demos) != 10:
        parser.error("Expected matching MIDI events and capture lengths for all ten demos")
    public = {video: decode(path) for video, path in zip(FIRST_NOTES, (args.reference_a, args.reference_b))}

    with args.output.open("w") as output:
        writer = csv.writer(output, delimiter="\t")
        writer.writerow([
            "demo", "reference", "variant", "first_note_youtube_seconds", "fine_alignment_ms",
            "upper_mid_difference_db", "stereo_side_difference_db", "envelope_median_error_db",
            "post_release_difference_db", "fm1_wav",
        ])
        for index, entry in enumerate(demos):
            name = entry["demo"]
            first = next(tick / 96 for tick, status, _, velocity in entry["notes"] if status == 0x90 and velocity)
            last = entry["notes"][-1][0] / 96
            paths, energies = {}, {}
            for variant, directory in (("baseline", args.baseline), ("candidate", args.candidate)):
                path = directory / name / f"{name}.wav"
                rate, samples = wavfile.read(path)
                if rate != 44100 or samples.ndim != 2 or samples.shape[1] != 2 or samples.dtype != np.int16:
                    parser.error(f"Expected 44.1 kHz, 16-bit stereo PCM in {path}")
                samples = resample_poly(samples.astype("float32") / PCM_SCALE, 80, 147, axis=0)
                times, energies[variant] = energy_tracks(samples)
                paths[variant] = path

            playing = (times >= first) & (times <= last)
            tail = (times >= last + 0.55) & (times < last + 0.90)
            for video, anchors in FIRST_NOTES.items():
                start = anchors[index] - first - 0.15
                clip = crop(public[video], start, len(samples) + 3 * RATE // 10)
                _, reference = energy_tracks(clip.astype("float32") / PCM_SCALE)
                reference, lag = align(reference, energies["baseline"], playing, len(times))
                active = playing & (reference[0] > reference[0].max() * 1e-4)
                for variant, energy in energies.items():
                    metrics = differences(energy, reference, active, tail)
                    writer.writerow([
                        name, video, variant, anchors[index], lag, *(round(value, 2) for value in metrics),
                        paths[variant],
                    ])


if __name__ == "__main__":
    main()

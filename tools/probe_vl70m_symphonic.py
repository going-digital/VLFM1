#!/usr/bin/env python3
"""Record and estimate the stationary taps of the VL70-m Symphonic effect."""

import argparse
import csv
from itertools import accumulate
from math import isfinite, log10, sqrt
from operator import mul
from pathlib import Path
import sys
import wave

from measure_vl70m_flanger import read_split_window
from probe_vl70m_flanger import Sequence


SPLIT_OFFSETS = (7, 16, 48)
WAH_UP_HP = 249  # Zero-based index across both factory banks.
FIELDS = ("case", "note_on_ms", "note_off_ms", "note", "delay_offset", "dry_channel")


def generate(output, channel, device):
    sequence = Sequence(channel, device)
    bank, program = divmod(WAH_UP_HP, 128)
    sequence.cc(0, 0, 33)
    sequence.cc(10, 32, bank)
    sequence.event(20, bytes((0xC0 | sequence.channel, program)))
    sequence.cc(250, 91, 0)
    sequence.cc(270, 94, 0)
    sequence.cc(290, 11, 127)
    sequence.parameter(310, (8, 0, 0x11), 127)  # Part dry level.
    sequence.parameter(330, (2, 1, 0x0C), 0)  # Reverb return.
    sequence.effect_parameters(350, 0x58, 0, 0)  # Variation to reverb and Chorus.
    sequence.parameter(390, (2, 1, 0x20), 0x44, 0)  # Symphonic.
    sequence.effect_parameters(430, 0x2C, 0, 64, 0)  # Return, pan, send to reverb.

    cases = [("dry-reference", 16, "")]
    cases += [(f"split-dry-{dry.lower()}-{offset}", offset, dry)
              for offset in SPLIT_OFFSETS for dry in ("L", "R")]
    cases.append(("dry-repeat", 16, ""))
    with output.with_suffix(".tsv").open("w", newline="") as table:
        writer = csv.writer(table, delimiter="\t", lineterminator="\n")
        writer.writerow(FIELDS)
        for index, (name, offset, dry) in enumerate(cases):
            start = 1000 + index * 5400
            sequence.cc(start, 2, 0)
            sequence.effect_parameters(start + 30, 0x22, 0, 0, offset)
            part_pan = {"L": 1, "R": 127, "": 64}[dry]
            sequence.effect_parameters(start + 100, 0x2C, 64 if dry else 0, 128 - part_pan, 0)
            sequence.cc(start + 180, 93, 0)
            sequence.cc(start + 200, 93, 127)
            sequence.cc(start + 220, 10, part_pan)
            for elapsed, note in ((500, 48), (2800, 55)):
                begin = start + elapsed
                end = begin + 1500
                sequence.cc(begin - 60, 2, 110)
                sequence.event(begin, bytes((0x90 | sequence.channel, note, 100)))
                sequence.event(end, bytes((0x80 | sequence.channel, note, 0)))
                sequence.cc(end + 30, 2, 0)
                writer.writerow((name, begin, end, note, offset, dry))
    end = 1000 + len(cases) * 5400
    sequence.event(end, bytes((0xC0 | sequence.channel, program - 1)))
    sequence.event(end + 350, bytes((0xC0 | sequence.channel, program)))
    sequence.save(output, end + 1000)


def difference(samples):
    return [b - a for a, b in zip(samples, samples[1:])]


def fit_taps(dry, wet, margin, exclusion):
    dry = difference(dry)
    observed = difference(wet)[margin:-margin]
    count = len(observed)
    energy = sum(map(mul, observed, observed))
    if not energy:
        return None
    accumulated = list(accumulate((x * x for x in dry), initial=0))
    candidates = range(2 * margin + 1)
    energies = [accumulated[i + count] - accumulated[i] for i in candidates]

    def strongest(signal, skip):
        best_start, best_value, best_reduction = 0, 0, 0.0
        for start in candidates:
            e = energies[start]
            if not e or abs(start - skip) <= exclusion:
                continue
            product = sum(map(mul, dry[start:start + count], signal))
            reduction = product * product / e
            if reduction > best_reduction:
                best_start, best_value, best_reduction = start, product, reduction
        return best_start, best_value

    first, product = strongest(observed, -exclusion - 1)
    if not product:
        return None
    driver = dry[first:first + count]
    gain = product / energies[first]
    residual = [y - gain * x for x, y in zip(driver, observed)]
    second, more = strongest(residual, first)
    if not more:
        residual_ratio = sum(map(mul, residual, residual)) / energy
        return [(margin - first, gain)], residual_ratio

    other = dry[second:second + count]
    cross = sum(map(mul, driver, other))
    product_other = sum(map(mul, other, observed))
    e_first, e_second = energies[first], energies[second]
    determinant = e_first * e_second - cross * cross
    if determinant <= 0:
        residual_ratio = sum(map(mul, residual, residual)) / energy
        return [(margin - first, gain)], residual_ratio
    gain_a = (product * e_second - product_other * cross) / determinant
    gain_b = (product_other * e_first - product * cross) / determinant
    ratio = sum((y - gain_a * a - gain_b * b) ** 2 for a, b, y in zip(driver, other, observed)) / energy
    return sorted(((margin - first, gain_a), (margin - second, gain_b))), ratio


def measure_window(audio, dry_channel, start_ms, stop_ms, max_lag_ms):
    rate = audio.getframerate()
    dry, wet, margin, levels = read_split_window(audio, int(dry_channel == "R"), start_ms, stop_ms, max_lag_ms)
    result = fit_taps(dry, wet, margin, max(1, round(rate * 0.00018)))
    if result is None:
        return (*levels, *("",) * 7, "unresolved")
    taps, ratio = result
    fitted = [value for lag, gain in taps for value in
              (f"{lag * 1000 / rate:.6f}", f"{lag * 44100 / rate:.3f}", f"{gain:.6f}")]
    if len(taps) == 1:
        fitted.extend(("", "", ""))
    status = "search_edge" if any(abs(lag) == margin for lag, _ in taps) else f"{len(taps)}_tap_fit"
    residual = f"{10 * log10(ratio):.2f}" if ratio else "-inf"
    return (*levels, *fitted, residual, status)


def measure(recording, timings, offset_ms, max_lag_ms, output):
    with wave.open(str(recording), "rb") as audio, timings.open(newline="") as table:
        if audio.getnchannels() != 2 or audio.getsampwidth() not in (2, 3, 4):
            raise ValueError("Expected stereo 16-, 24- or 32-bit integer PCM")
        rows = csv.DictReader(table, delimiter="\t")
        if rows.fieldnames != list(FIELDS):
            raise ValueError("Expected a timing TSV from the Symphonic probe")
        report = csv.writer(output, delimiter="\t", lineterminator="\n")
        report.writerow(("case", "note", "delay_offset", "window", "dry_channel", "dry_dbfs", "wet_dbfs",
                         "full_scale_samples", "first_lag_ms", "first_samples_44100", "first_gain",
                         "second_lag_ms", "second_samples_44100", "second_gain", "residual_db", "status"))
        found = False
        for row in rows:
            dry = row["dry_channel"]
            if not dry:
                continue
            if dry not in ("L", "R"):
                raise ValueError(f"Unexpected dry channel {dry}")
            found = True
            begin, end = int(row["note_on_ms"]) + offset_ms, int(row["note_off_ms"]) + offset_ms
            for name, start, stop in (("attack", begin, begin + 120), ("held", end - 210, end - 90)):
                report.writerow((row["case"], row["note"], row["delay_offset"], name, dry,
                                 *measure_window(audio, dry, start, stop, max_lag_ms)))
        if not found:
            raise ValueError("No split-channel trials in the timing TSV")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    generator = commands.add_parser("generate", help="Write probe MIDI and its timing TSV")
    generator.add_argument("output", type=Path)
    generator.add_argument("--channel", type=int, choices=range(1, 17), default=1)
    generator.add_argument("--device", type=int, choices=range(1, 17), default=1)
    reader = commands.add_parser("measure", help="Fit two stationary tap delays per channel")
    reader.add_argument("recording", type=Path)
    reader.add_argument("timings", type=Path)
    reader.add_argument("--start-ms", required=True, type=float, help="Position of MIDI time zero in the WAV")
    reader.add_argument("--max-lag-ms", type=float, default=12)
    args = parser.parse_args()
    try:
        if args.command == "generate":
            if args.output.suffix.lower() != ".mid":
                parser.error("Output filename must end with .mid.")
            generate(args.output, args.channel, args.device)
        else:
            if not isfinite(args.start_ms) or not isfinite(args.max_lag_ms) or args.max_lag_ms <= 0:
                parser.error("Use a finite start offset and a finite positive search limit.")
            measure(args.recording, args.timings, args.start_ms, args.max_lag_ms, sys.stdout)
    except (OSError, ValueError, wave.Error) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()

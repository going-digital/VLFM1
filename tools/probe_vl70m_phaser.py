#!/usr/bin/env python3
"""Generate and measure stationary VL70-m Phaser transfer responses."""

import argparse
import csv
from itertools import product
from math import isfinite
from pathlib import Path
import sys
import wave

from measure_vl70m_insert_probe import dbfs, pcm_frames
from probe_vl70m_flanger import Sequence


VINTGLD = 1
PHASE_OFFSET = 74
# A return of zero provides an electrical and mixer leakage reference.
CASES = (
    *((stage, diffusion, 64, 64, pan) for stage, diffusion, pan in product((4, 6, 8), (0, 1), (1, 127))),
    *((6, 1, 104, 64, pan) for pan in (1, 127)),
    *((6, 1, 64, 0, pan) for pan in (1, 127)),
)
FIELDS = ("case", "note_on_ms", "note_off_ms", "note", "stage", "diffusion", "feedback", "return", "dry_channel")


def generate(output, channel, device):
    sequence = Sequence(channel, device)
    sequence.cc(0, 0, 33)
    sequence.cc(10, 32, 0)
    sequence.event(20, bytes((0xC0 | sequence.channel, VINTGLD)))
    sequence.cc(250, 91, 0)
    sequence.cc(270, 94, 0)
    sequence.cc(290, 11, 127)
    sequence.parameter(310, (8, 0, 0x11), 127)
    sequence.parameter(330, (2, 1, 0x0C), 0)
    sequence.effect_parameters(350, 0x58, 0, 0)
    sequence.effect_parameters(390, 0x22, 0, 0, PHASE_OFFSET, 64)
    sequence.effect_parameters(460, 0x2C, 0, 64, 0)

    with output.with_suffix(".tsv").open("w", newline="") as table:
        writer = csv.writer(table, delimiter="\t", lineterminator="\n")
        writer.writerow(FIELDS)
        for index, (stage, diffusion, feedback, wet, pan) in enumerate(CASES):
            start = 1000 + index * 4400
            sequence.cc(start, 2, 0)
            sequence.parameter(start + 30, (2, 1, 0x25), feedback)
            sequence.effect_parameters(start + 60, 0x30, stage, diffusion)
            sequence.effect_parameters(start + 100, 0x2C, wet, 128 - pan)
            sequence.cc(start + 160, 93, 0)
            sequence.cc(start + 180, 93, 127)
            sequence.cc(start + 200, 10, pan)
            for elapsed, note in ((500, 48), (2300, 55)):
                begin = start + elapsed
                end = begin + 1400
                sequence.cc(begin - 60, 2, 108)
                sequence.event(begin, bytes((0x90 | sequence.channel, note, 100)))
                sequence.event(end, bytes((0x80 | sequence.channel, note, 0)))
                sequence.cc(end + 30, 2, 0)
                writer.writerow((index + 1, begin, end, note, stage, diffusion, feedback, wet, "L" if pan == 1 else "R"))
    end = 1000 + len(CASES) * 4400
    sequence.event(end, bytes((0xC0 | sequence.channel, 0)))
    sequence.event(end + 350, bytes((0xC0 | sequence.channel, VINTGLD)))
    sequence.save(output, end + 1000)


def transfer(pcm, rate, numpy):
    # H1 transfer estimate from half-overlapped Hann windows. Keep only
    # excited bins. Coherence helps identify noise and unstable estimates.
    length = 1 << round(numpy.log2(rate * 0.043))
    starts = range(0, len(pcm) - length + 1, length // 2)
    window = numpy.hanning(length)[:, None]
    dry_power = numpy.zeros(length // 2 + 1)
    wet_power = numpy.zeros_like(dry_power)
    cross = numpy.zeros_like(dry_power, dtype=complex)
    for start in starts:
        frame = pcm[start:start + length]
        dry, wet = numpy.fft.rfft((frame - frame.mean(axis=0)) * window, axis=0).T
        dry_power += numpy.abs(dry) ** 2
        wet_power += numpy.abs(wet) ** 2
        cross += dry.conj() * wet
    frequencies = numpy.fft.rfftfreq(length, d=1 / rate)
    peak = dry_power.max()
    if peak == 0:
        return
    useful = (dry_power >= peak * 1e-5) & (frequencies >= 30) & (frequencies <= min(18000, rate * 0.45))
    for index in numpy.flatnonzero(useful):
        value = cross[index] / dry_power[index]
        denominator = dry_power[index] * wet_power[index]
        coherence = min(1.0, abs(cross[index]) ** 2 / denominator) if denominator else 0
        yield (f"{frequencies[index]:.3f}", dbfs(abs(value), 1),
               f"{numpy.angle(value, deg=True):.3f}", f"{coherence:.5f}")


def measure(recording, timings, offset_ms, output):
    import numpy

    with wave.open(str(recording), "rb") as audio, timings.open(newline="") as table:
        width, rate = audio.getsampwidth(), audio.getframerate()
        if audio.getnchannels() != 2 or width not in (2, 3, 4) or rate < 8000:
            raise ValueError("Expected stereo 16-, 24- or 32-bit integer PCM sampled at 8 kHz or higher")
        reader = csv.DictReader(table, delimiter="\t")
        if reader.fieldnames != list(FIELDS):
            raise ValueError("Expected a timing TSV from the Phaser probe")
        report = csv.writer(output, delimiter="\t", lineterminator="\n")
        report.writerow((*FIELDS, "window", "dry_dbfs", "wet_dbfs", "full_scale_samples",
                         "frequency_hz", "gain_db", "phase_deg", "coherence"))
        scale = 1 << (8 * width - 1)
        for row in reader:
            if row["dry_channel"] not in ("L", "R"):
                raise ValueError(f"Invalid dry channel for case {row['case']}")
            begin = int(row["note_on_ms"]) + offset_ms
            for window, first, last in (("attack", 0, 210), ("held", 350, 1200)):
                start = round((begin + first) * rate / 1000)
                stop = round((begin + last) * rate / 1000)
                if start < 0 or stop > audio.getnframes():
                    raise ValueError(f"Recording is too short for the {window} window of case {row['case']}")
                audio.setpos(start)
                frames = audio.readframes(stop - start)
                if len(frames) != (stop - start) * 2 * width:
                    raise ValueError(f"Truncated PCM data in case {row['case']}")
                pcm = numpy.asarray(list(pcm_frames(frames, width)), dtype=float)
                if row["dry_channel"] == "R":
                    pcm = pcm[:, ::-1]
                rms = numpy.std(pcm, axis=0)
                clipped = numpy.count_nonzero((pcm == -scale) | (pcm == scale - 1))
                prefix = (*row.values(), window, *(dbfs(v, scale) for v in rms), clipped)
                for result in list(transfer(pcm, rate, numpy)) or [("", "", "", "")]:
                    report.writerow((*prefix, *result))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    generator = commands.add_parser("generate", help="Write probe MIDI and the note timing TSV")
    generator.add_argument("output", type=Path)
    generator.add_argument("--channel", type=int, choices=range(1, 17), default=1)
    generator.add_argument("--device", type=int, choices=range(1, 17), default=1)
    reader = commands.add_parser("measure", help="Report gain, phase and coherence by frequency")
    reader.add_argument("recording", type=Path)
    reader.add_argument("timings", type=Path)
    reader.add_argument("--start-ms", required=True, type=float, help="Position of MIDI time zero in the WAV")
    args = parser.parse_args()
    try:
        if args.command == "generate":
            if args.output.suffix.lower() != ".mid":
                parser.error("Output filename must end with .mid.")
            generate(args.output, args.channel, args.device)
        else:
            if not isfinite(args.start_ms):
                parser.error("Use a finite start offset.")
            measure(args.recording, args.timings, args.start_ms, sys.stdout)
    except (ImportError, OSError, ValueError, wave.Error) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()

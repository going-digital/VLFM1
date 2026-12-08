#!/usr/bin/env python3
"""Generate and analyze a stock VL70-m Echo and Cross Delay recording."""

import argparse
import csv
from dataclasses import dataclass
from math import isfinite, sqrt
from operator import mul
from pathlib import Path
import sys
import wave

from measure_vl70m_insert_probe import dbfs, pcm_frames
from probe_vl70m_flanger import Sequence


@dataclass(frozen=True)
class Trial:
    name: str
    effect: int
    parameters: tuple[int, ...]
    taps: tuple[tuple[str, int], ...]
    return_level: int = 64
    insert_mix: int = 0  # Zero selects the system routing.
    part_pan: int = 64


JAZZY_GTR = 73  # Zero-based factory bank 1 program.
ECHO = (1200, 64, 1650, 64, 10, 2200, 2950)
ECHO_FIRST = (("echo-left-1", 1200), ("echo-right-1", 1650))
ECHO_SECOND = (("echo-left-2", 2200), ("echo-right-2", 2950))
CROSS_FIRST = (("cross-leg-1", 1200), ("cross-leg-2", 1950), ("cross-both-legs", 3150))
CROSS_SECOND = (("cross-repeat-1", 4350), ("cross-repeat-2", 5100))
TRIALS = (
    Trial("echo-dry", 7, (*ECHO, 0), ECHO_FIRST + ECHO_SECOND, 0),
    Trial("echo-first", 7, (*ECHO, 0), ECHO_FIRST + ECHO_SECOND),
    Trial("echo-both", 7, (*ECHO, 96), ECHO_FIRST + ECHO_SECOND),
    Trial("echo-insert", 7, (*ECHO, 96), ECHO_FIRST + ECHO_SECOND, insert_mix=64),
    Trial("cross-dry", 8, (1200, 1950, 64, 2, 10), CROSS_FIRST, 0),
    Trial("cross-input-left", 8, (1200, 1950, 64, 0, 10), CROSS_FIRST, part_pan=1),
    Trial("cross-input-right", 8, (1200, 1950, 64, 1, 10), CROSS_FIRST, part_pan=127),
    Trial("cross-input-both", 8, (1200, 1950, 64, 2, 10), CROSS_FIRST),
    Trial("cross-feedback", 8, (1200, 1950, 99, 2, 10), CROSS_FIRST + CROSS_SECOND),
    Trial("cross-insert", 8, (1200, 1950, 99, 2, 10), CROSS_FIRST + CROSS_SECOND, insert_mix=64),
)
FIELDS = ("case", "note", "note_on_ms", "note_off_ms", "candidate", "nominal_tenths_ms")


def verify_controls(research):
    from capture_factory_delay import check_stereo_delay, words
    from capture_factory_modulation import live_mixer, send_cc
    from capture_factory_reverb import capture_class
    from check_nrpn import execute
    from check_reverb_layout import patch_settings

    rom = (research / "vl70m_swapped.bin").read_bytes()
    analysis = research / "analysis"
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    capture = capture_class(analysis)
    factory_part, factory_effects = list(patch_settings(rom))[JAZZY_GTR]
    for trial in TRIALS:
        part, effects = bytearray(factory_part), bytearray(factory_effects)
        insert = bool(trial.insert_mix)
        part[0x11:0x15] = (127, 0, 0, 0 if insert else 127)
        effects[12] = effects[32] = 0
        effects[41:43] = (trial.effect, 0)
        effects[63:69] = (trial.return_level, 64, 0, 0, int(not insert), 0)
        effects[74:76] = (0, 60)
        if insert:
            effects[62] = trial.insert_mix
        for index, parameter in enumerate(trial.parameters):
            start = 43 + 2 * index
            effects[start:start + 2] = divmod(parameter, 128)
        cpu = live_mixer(capture, rom, ram, part, effects)
        execute(cpu, 0x5090)
        execute(cpu, 0x536E)
        if trial.part_pan != 64:
            send_cc(cpu, 10, trial.part_pan)
        dry = {1: (0, 255), 64: (8, 8), 127: (255, 0)}[trial.part_pan]
        returned = (24, 24) if trial.return_level else (255, 255)
        expected = ((255, 255, 0, 0, *returned, 0, 0, 16, 16) if insert
                    else (*dry, *dry, *returned, 255, 255, 0, 0))
        routing = (0x46, 0x57, 0x10, 0x11, 0x4A, 0x5B, 0x72, 0x73, 0x7A, 0x7B)
        muted = (0x32, 4, 0x38, 0x39, 0x3A, 0x3B, 0x0A, 0x0B)
        if tuple(cpu.writes[9, slot] for slot in routing + muted) != expected + (255,) * len(muted):
            raise ValueError(f"Unexpected H8 mixer routing for {trial.name}")
        taps = check_stereo_delay(effects, *words(cpu.writes), cpu.read(0x20A8AB, 1))
        print(f"{trial.name} H8 tap words " + ", ".join(f"{slot}={value}" for slot, value in taps.items()))


def generate(output, channel, device):
    sequence = Sequence(channel, device)
    sequence.cc(0, 0, 33)
    sequence.cc(10, 32, 0)
    program_change = 0xC0 | sequence.channel
    rows = []
    for index, trial in enumerate(TRIALS):
        start = 100 + 2600 * index
        sequence.event(start, bytes((program_change, 0)))
        sequence.event(start + 120, bytes((program_change, JAZZY_GTR)))
        for elapsed, controller, value in ((270, 2, 0), (285, 91, 0), (300, 93, 0),
                                            (315, 94, 0), (330, 10, trial.part_pan), (345, 11, 127)):
            sequence.cc(start + elapsed, controller, value)
        sequence.parameter(start + 360, (8, 0, 0x11), 127)
        sequence.parameter(start + 375, (2, 1, 0x0C), 0)
        sequence.parameter(start + 390, (2, 1, 0x2C), 0)
        sequence.parameter(start + 405, (2, 1, 0x5A), int(not trial.insert_mix))
        sequence.parameter(start + 420, (2, 1, 0x40), trial.effect, 0)
        sequence.effect_parameters(start + 435, 0x56, trial.return_level, 64, 0, 0)
        for param, value in enumerate(trial.parameters):
            sequence.parameter(start + 480 + param * 15, (2, 1, 0x42 + 2 * param), *divmod(value, 128))
        sequence.effect_parameters(start + 610, 0x70, 0, 60)
        if trial.insert_mix:
            sequence.parameter(start + 640, (2, 1, 0x54), *divmod(trial.insert_mix, 128))
            sequence.parameter(start + 655, (2, 1, 0x5B), 0)
        else:
            sequence.cc(start + 650, 94, 127)
        for elapsed, note in ((800, 57), (1700, 62)):
            begin = start + elapsed
            end = begin + 26
            sequence.cc(begin - 30, 2, 110)
            sequence.event(begin, bytes((0x90 | sequence.channel, note, 100)))
            sequence.event(end, bytes((0x80 | sequence.channel, note, 0)))
            sequence.cc(end + 6, 2, 0)
            rows.extend((trial.name, note, begin, end, tap, nominal) for tap, nominal in trial.taps)
    end = 100 + 2600 * len(TRIALS)
    sequence.event(end, bytes((program_change, 0)))
    sequence.event(end + 150, bytes((program_change, JAZZY_GTR)))
    sequence.save(output, end + 1000)
    with output.with_suffix(".tsv").open("w", newline="") as table:
        writer = csv.writer(table, delimiter="\t", lineterminator="\n")
        writer.writerow(FIELDS)
        writer.writerows(rows)


def fit(source, observed, margin, rate, scale):
    reference = [b - a for a, b in zip(source, source[1:])]
    source_energy = sum(map(mul, reference, reference))
    values = [b - a for a, b in zip(observed, observed[1:])]
    scores = []
    for index in range(2 * margin + 1):
        region = values[index:index + len(reference)]
        energy = sum(map(mul, region, region))
        scores.append(sum(map(mul, reference, region)) / sqrt(source_energy * energy) if source_energy and energy else 0)
    index = max(range(len(scores)), key=lambda i: abs(scores[i]))
    wet = observed[index:index + len(source)]
    dry_mean, wet_mean = sum(source) / len(source), sum(wet) / len(wet)
    variance = sum((x - dry_mean) ** 2 for x in source)
    wet_variance = sum((x - wet_mean) ** 2 for x in wet)
    full_scale = sum(x in (-scale, scale - 1) for x in (*source, *observed))
    levels = (dbfs(sqrt(variance / len(source)), scale), dbfs(sqrt(wet_variance / len(wet)), scale), full_scale)
    if not variance or not scores[index]:
        return (*levels, "", "", "", "", "unresolved")
    gain = sum((x - dry_mean) * (y - wet_mean) for x, y in zip(source, wet)) / variance
    allowed = max(1, round(rate * 0.00018))
    alternative = max((abs(s) for i, s in enumerate(scores) if abs(i - index) > allowed), default=0)
    status = "candidate"
    if full_scale:
        status = "clipped"
    elif index in (0, len(scores) - 1):
        status = "search_edge"
    elif abs(scores[index]) < 0.3 or alternative > 0.95 * abs(scores[index]):
        status = "ambiguous"
    return (*levels, index - margin, f"{gain:.6f}", f"{scores[index]:.5f}", f"{alternative:.5f}", status)


def read_channels(audio, start, count):
    if start < 0 or start + count > audio.getnframes():
        raise ValueError("Recording does not cover the requested dry and delayed windows")
    audio.setpos(start)
    return tuple(zip(*pcm_frames(audio.readframes(count), audio.getsampwidth())))


def measure(recording, timings, offset_ms, search_ms, output):
    with wave.open(str(recording), "rb") as audio, timings.open(newline="") as table:
        if audio.getnchannels() != 2 or audio.getsampwidth() not in (2, 3, 4):
            raise ValueError("Expected stereo 16-, 24- or 32-bit integer PCM")
        rows = csv.DictReader(table, delimiter="\t")
        if rows.fieldnames != list(FIELDS):
            raise ValueError("Expected the stereo delay probe timing TSV")
        rate = audio.getframerate()
        scale = 1 << (8 * audio.getsampwidth() - 1)
        margin = max(1, round(rate * search_ms / 1000))
        count = max(2, round(rate * 0.048))
        report = csv.writer(output, delimiter="\t", lineterminator="\n")
        report.writerow((*FIELDS, "dry_channel", "wet_channel", "dry_dbfs", "candidate_dbfs", "full_scale_samples",
                         "lag_ms", "lag_samples_44100", "gain", "correlation", "runner_up_abs", "status"))
        for row in rows:
            start = round(rate * (float(row["note_on_ms"]) + offset_ms) / 1000)
            nominal = round(rate * int(row["nominal_tenths_ms"]) / 10000)
            dry = read_channels(audio, start, count)
            wet = read_channels(audio, start + nominal - margin, count + 2 * margin)
            for dry_name, source in zip("LR", dry):
                for wet_name, observed in zip("LR", wet):
                    dry_level, wet_level, clipped, delta, gain, score, runner, status = fit(
                        source, observed, margin, rate, scale)
                    lag = ("", "") if delta == "" else (f"{(nominal + delta) * 1000 / rate:.6f}",
                                                         f"{(nominal + delta) * 44100 / rate:.3f}")
                    report.writerow((*row.values(), dry_name, wet_name, dry_level, wet_level, clipped,
                                     *lag, gain, score, runner, status))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    generator = commands.add_parser("generate", help="Write probe MIDI and its timing TSV")
    generator.add_argument("output", type=Path)
    generator.add_argument("--channel", type=int, choices=range(1, 17), default=1)
    generator.add_argument("--device", type=int, choices=range(1, 17), default=1)
    generator.add_argument("--verify-research", type=Path, help="Replay trial settings using the local H8 ROM")
    reader = commands.add_parser("measure", help="Find delayed copies of the dry attack")
    reader.add_argument("recording", type=Path)
    reader.add_argument("timings", type=Path)
    reader.add_argument("--start-ms", type=float, required=True, help="MIDI time zero in the WAV")
    reader.add_argument("--search-ms", type=float, default=2, help="Maximum deviation from each nominal delay")
    args = parser.parse_args()
    try:
        if args.command == "generate":
            if args.output.suffix.lower() != ".mid":
                parser.error("Output filename must end with .mid")
            if args.verify_research:
                verify_controls(args.verify_research)
            generate(args.output, args.channel, args.device)
        else:
            if not isfinite(args.start_ms) or not isfinite(args.search_ms) or args.search_ms <= 0:
                parser.error("Use a finite start offset and a finite positive search radius")
            measure(args.recording, args.timings, args.start_ms, args.search_ms, sys.stdout)
    except (OSError, ValueError, wave.Error) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()

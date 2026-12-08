#!/usr/bin/env python3
"""Replay the same factory wind-controller gesture on the VL70-m and FM-1."""

import argparse
from contextlib import contextmanager
import csv
from math import isfinite, log2, sqrt
from pathlib import Path
import sys
import wave

from measure_vl70m_insert_probe import dbfs, measure_window, pcm_frames
from pack_factory import factory_records
from probe_vl70m_flanger import Sequence
from probe_vl70m_portamento import pitch


REPRESENTATIVE = (0, 1, 7, 13, 37, 61, 63, 66, 76, 85, 128 + 58, 128 + 80)
VOICE_CONTROLS = (
    ("Shakuha!", 126, (0xB0, 13)),
    ("Macro", 107, (0xB0, 16)),
    ("Moby", 103, (0xD0,)),
)
PHRASE_MS = 2150
PANIC_MS = 1900
NOTE_ON_MS, BREATH_RAMP_MS = 204, 400
IDLE_WINDOW, SOFT_WINDOW = (100, 190), (285, 385)
WINDOWS = (
    ("idle", *IDLE_WINDOW), ("soft", *SOFT_WINDOW), ("full", 595, 695),
    ("bend", 845, 945), ("legato", 1140, 1240), ("return", 1500, 1600),
    ("release", 1710, 1830), ("after-panic", 2000, 2100),
)
CONTROL_PHRASE_MS, CONTROL_PANIC_MS = 3220, 2960
CONTROL_HIGH_MS, CONTROL_RETURN_MS, CONTROL_RELEASE_MS = 1220, 2040, 2700
CONTROL_WINDOWS = (
    ("idle", *IDLE_WINDOW), ("control-low", 900, 1120), ("control-high", 1800, 1990),
    ("control-return", 2470, 2670), ("release", 2780, 2900), ("after-panic", 3060, 3160),
)
FIELDS = ("bank", "program", "patch", "phase", "start_ms", "stop_ms")
LEVELS = ("rms_left_dbfs", "rms_right_dbfs", "peak_left_dbfs", "peak_right_dbfs", "full_scale_samples")
PITCH_PHASES = frozenset(("soft", "full", "bend", "legato", "return",
                          "control-low", "control-high", "control-return"))


def select_program(bank, program):
    # The pauses let the VL70-m load the patch before the first controller burst.
    yield 0, 0xB0, 120, 0
    yield 5, 0xB0, 121, 0
    yield 10, 0xE0, 0, 64
    yield 15, 0xB0, 0, 33
    yield 20, 0xB0, 32, bank
    yield 25, 0xC0, program


def phrase(bank, program):
    yield from select_program(bank, program)
    yield 80, 0xB0, 2, 0
    yield 200, 0xB0, 2, 32
    yield NOTE_ON_MS, 0x90, 60, 96
    for step in range(1, 17):
        yield BREATH_RAMP_MS + step * 5, 0xB0, 2, 32 + step * 5
    for step in range(1, 17):
        # Interleave breath and 14-bit pitch bend at a rate TRS MIDI can carry.
        bend = 8192 + step * 257
        yield 700 + step * 5, 0xE0, bend & 127, bend >> 7
        yield 702 + step * 5, 0xB0, 2, 112 - step
    yield 1000, 0x90, 67, 102
    yield 1004, 0xB0, 2, 108
    yield 1300, 0x80, 67, 0
    yield 1350, 0xE0, 0, 64
    yield 1660, 0x80, 60, 0
    yield 1700, 0xB0, 2, 0
    yield PANIC_MS, 0xB0, 120, 0


def control_phrase(program, controller):
    yield from select_program(0, program)
    for elapsed, send in ((80, 91), (85, 93), (90, 94)):
        yield elapsed, 0xB0, send, 0
    yield 175, *controller, 0
    yield 200, 0xB0, 2, 111
    yield NOTE_ON_MS, 0x90, 60, 96
    yield CONTROL_HIGH_MS, *controller, 127
    yield CONTROL_RETURN_MS, *controller, 0
    yield CONTROL_RELEASE_MS, 0x80, 60, 0
    yield CONTROL_RELEASE_MS + 40, 0xB0, 2, 0
    yield CONTROL_PANIC_MS, 0xB0, 120, 0


def generate(rom, output, channel, full_bank, voice_controls=False):
    records = list(factory_records(rom.read_bytes()))
    if voice_controls:
        trials = [(index, control_phrase(index, controller)) for _, index, controller in VOICE_CONTROLS]
        windows = CONTROL_WINDOWS
        phrase_ms, panic_ms = CONTROL_PHRASE_MS, CONTROL_PANIC_MS
    else:
        programs = range(len(records)) if full_bank else REPRESENTATIVE
        trials = [(index, phrase(*divmod(index, 128))) for index in programs]
        windows = WINDOWS
        phrase_ms, panic_ms = PHRASE_MS, PANIC_MS
    sequence = Sequence(channel, 1)
    panel_time = 0
    panel_path = output.with_suffix(".panel.txt")
    with output.with_suffix(".tsv").open("w", newline="") as timings, panel_path.open("w") as panel:
        table = csv.writer(timings, delimiter="\t", lineterminator="\n")
        table.writerow(FIELDS)
        if channel != 1:
            panel.write(f"tap GLO\nturn K1 {channel - 1}\nwait 30\n")
        panel.write("wav wind.wav\n")
        for row, (index, messages) in enumerate(trials):
            offset = (row + 1) * phrase_ms
            bank, program = divmod(index, 128)
            name = records[index][:8].decode("ascii").rstrip(" \0")
            for elapsed, status, *data in messages:
                time = offset + elapsed
                message = bytes((status | sequence.channel, *data))
                sequence.event(time, message)
                if time < panel_time:
                    raise ValueError(f"MIDI event at {time} ms overlaps a simulator command")
                if time != panel_time:
                    panel.write(f"wait {time - panel_time}\n")
                # The panel runner takes a third byte even for Program Change.
                panel_bytes = message if len(message) == 3 else message + b"\0"
                panel.write(f"midi TRS {panel_bytes.hex(' ').upper()}\n")
                # fm1-base advances the simulator by 2 ms for each MIDI command.
                panel_time = time + 2
                if status == 0xC0:
                    panel.write(f"wait 45\nexpect bank {bank}\nexpect program {program}\n")
                    panel_time += 45
                if voice_controls and elapsed in (CONTROL_HIGH_MS, CONTROL_RETURN_MS):
                    panel.write("expect note 60\nexpect gate 1\n")
                if elapsed == panic_ms:
                    panel.write("expect peak_db_min -80\npeakreset\n")
            for phase, begin, end in windows:
                table.writerow((bank + 1, program + 1, name, phase, offset + begin, offset + end))
        stop = (len(trials) + 1) * phrase_ms
        panel.write(f"wait {stop - panel_time}\nwavstop\nexpect note 128\nexpect engine_failed 0\n")
    sequence.save(output, stop)


@contextmanager
def open_recording(recording):
    with wave.open(str(recording), "rb") as audio:
        if audio.getnchannels() != 2 or audio.getsampwidth() not in (2, 3, 4):
            raise ValueError("Expected stereo 16-, 24- or 32-bit integer PCM WAV")
        yield audio


@contextmanager
def read_timings(timings):
    with timings.open(newline="") as source:
        table = csv.DictReader(source, delimiter="\t")
        if table.fieldnames != list(FIELDS):
            raise ValueError("Expected the timing TSV from the wind probe")
        yield table


def measure(recording, timings, start_ms):
    with open_recording(recording) as audio, read_timings(timings) as rows:
        report = csv.writer(sys.stdout, delimiter="\t", lineterminator="\n")
        report.writerow((*FIELDS, *LEVELS))
        for row in rows:
            begin, end = (start_ms + int(row[field]) for field in ("start_ms", "stop_ms"))
            report.writerow((*row.values(), *measure_window(audio, begin, end)))


def estimate_pitch(audio, start_ms, stop_ms, levels):
    rate = audio.getframerate()
    start, stop = (round(rate * time / 1000) for time in (start_ms, stop_ms))
    channel = int(float(levels[1]) > float(levels[0]))
    audio.setpos(start)
    samples = [frame[channel] for frame in pcm_frames(audio.readframes(stop - start), audio.getsampwidth())]
    stride = max(1, round(rate / 11025))
    reduced = [sum(samples[i:i + stride]) / stride for i in range(0, len(samples) - stride + 1, stride)]
    return pitch(reduced, rate / stride, 35, 1400)


def soft_onset(audio, soft_window_start, levels):
    """Return the first sustained audible block after the soft Note On."""
    phrase_start = soft_window_start - SOFT_WINDOW[0]
    idle_levels = measure_window(audio, *(phrase_start + time for time in IDLE_WINDOW))
    idle = max(map(float, idle_levels[:2]))
    steady = max(map(float, levels[:2]))
    if not isfinite(steady) or steady < idle + 12:
        return None
    threshold = max(steady - 20, idle + 12)
    block_ms = 4
    previous_audible = False
    for time in range(NOTE_ON_MS, BREATH_RAMP_MS, block_ms):
        start = phrase_start + time
        block = measure_window(audio, start, start + block_ms)
        audible = max(map(float, block[:2])) >= threshold
        if audible and previous_audible:
            return time - NOTE_ON_MS - block_ms
        previous_audible = audible
    return None


def aligned_pcm_error(first, second, begin, end, first_offset, second_offset):
    rate = first.getframerate()
    first_width, second_width = first.getsampwidth(), second.getsampwidth()
    first_start, first_stop = (round(rate * (time + first_offset) / 1000) for time in (begin, end))
    second_start, second_stop = (round(rate * (time + second_offset) / 1000) for time in (begin, end))
    count = first_stop - first_start
    if count != second_stop - second_start:
        raise ValueError("PCM error requires offsets aligned to whole sample frames")
    first.setpos(first_start)
    second.setpos(second_start)
    first_scale = 1 << (first_width * 8 - 1)
    second_scale = 1 << (second_width * 8 - 1)
    first_data, second_data = first.readframes(count), second.readframes(count)
    if len(first_data) != count * first_width * 2 or len(second_data) != count * second_width * 2:
        raise ValueError("A recording ended inside the PCM comparison window")
    first_frames = pcm_frames(first_data, first_width)
    second_frames = pcm_frames(second_data, second_width)
    peak = square = 0.0
    for reference, candidate in zip(first_frames, second_frames):
        for a, b in zip(reference, candidate):
            delta = abs(b / second_scale - a / first_scale)
            peak = max(peak, delta)
            square += delta * delta
    return dbfs(sqrt(square / (2 * count)), 1), dbfs(peak, 1)


def compare(reference, candidate, timings, reference_start_ms, candidate_start_ms, pcm_error=False):
    with (
        open_recording(reference) as first,
        open_recording(candidate) as second,
        read_timings(timings) as rows,
    ):
        if pcm_error and first.getframerate() != second.getframerate():
            raise ValueError("PCM error requires the same sample rate in both recordings")
        report = csv.writer(sys.stdout, delimiter="\t", lineterminator="\n")
        metrics = (*LEVELS, "pitch_hz", "periodicity")
        error_fields = ("pcm_rms_error_dbfs", "pcm_peak_error_dbfs") if pcm_error else ()
        report.writerow((*FIELDS, *(f"reference_{field}" for field in metrics),
                         *(f"candidate_{field}" for field in metrics),
                         "rms_left_delta_db", "rms_right_delta_db", "pitch_delta_cents",
                         "reference_soft_onset_ms", "candidate_soft_onset_ms", "soft_onset_delta_ms",
                         *error_fields))
        for row in rows:
            begin, end = (int(row[field]) for field in ("start_ms", "stop_ms"))
            first_levels = measure_window(first, begin + reference_start_ms, end + reference_start_ms)
            second_levels = measure_window(second, begin + candidate_start_ms, end + candidate_start_ms)
            first_pitch = second_pitch = (None, None)
            if row["phase"] in PITCH_PHASES:
                first_pitch = estimate_pitch(first, begin + reference_start_ms, end + reference_start_ms, first_levels)
                second_pitch = estimate_pitch(second, begin + candidate_start_ms, end + candidate_start_ms, second_levels)
            rms_deltas = []
            for a, b in zip(map(float, first_levels[:2]), map(float, second_levels[:2])):
                rms_deltas.append(f"{b - a:.2f}" if isfinite(a) and isfinite(b) else "")
            cents = 1200 * log2(second_pitch[0] / first_pitch[0]) if first_pitch[0] and second_pitch[0] else None
            first_onset = second_onset = onset_delta = None
            if row["phase"] == "soft":
                first_onset = soft_onset(first, begin + reference_start_ms, first_levels)
                second_onset = soft_onset(second, begin + candidate_start_ms, second_levels)
                if first_onset is not None and second_onset is not None:
                    onset_delta = second_onset - first_onset
            errors = ()
            if pcm_error:
                errors = aligned_pcm_error(first, second, begin, end, reference_start_ms, candidate_start_ms)
            report.writerow((*row.values(), *first_levels, *format_pitch(first_pitch),
                             *second_levels, *format_pitch(second_pitch), *rms_deltas,
                             f"{cents:.2f}" if cents is not None else "",
                             first_onset, second_onset, onset_delta, *errors))


def format_pitch(estimate):
    return [f"{value:.4f}" if value is not None else "" for value in estimate]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    create = commands.add_parser("generate", help="Write MIDI, window timings and a panel replay script")
    create.add_argument("rom", type=Path, help="Byte-swapped VL70-m ROM")
    create.add_argument("output", type=Path, help="Destination .mid file")
    create.add_argument("--channel", type=int, choices=range(1, 17), default=1)
    scope = create.add_mutually_exclusive_group()
    scope.add_argument("--all", action="store_true", help="Include both complete factory banks")
    scope.add_argument("--voice-controls", action="store_true", help="Play held CC13, CC16 and channel-pressure gestures")
    analyze = commands.add_parser("measure", help="Measure the test windows in a recording")
    analyze.add_argument("recording", type=Path, help="Unprocessed stereo PCM WAV")
    analyze.add_argument("timings", type=Path, help="TSV generated with the MIDI")
    analyze.add_argument("--start-ms", type=float, required=True, help="Position of MIDI time zero in the WAV")
    pair = commands.add_parser("compare", help="Compare stereo levels and estimated pitch in two recordings")
    pair.add_argument("reference", type=Path, help="Reference stereo PCM WAV")
    pair.add_argument("candidate", type=Path, help="Candidate stereo PCM WAV")
    pair.add_argument("timings", type=Path, help="TSV generated with the MIDI")
    pair.add_argument("--reference-start-ms", type=float, required=True, help="MIDI time zero in the reference WAV")
    pair.add_argument("--candidate-start-ms", type=float, required=True, help="MIDI time zero in the candidate WAV")
    pair.add_argument("--pcm-error", action="store_true", help="Compare sample-aligned PCM at the same sample rate")
    args = parser.parse_args()
    try:
        if args.command == "generate":
            if args.output.suffix.lower() != ".mid":
                parser.error("Output filename must end with .mid")
            generate(args.rom, args.output, args.channel, args.all, args.voice_controls)
        elif args.command == "measure":
            measure(args.recording, args.timings, args.start_ms)
        else:
            compare(args.reference, args.candidate, args.timings, args.reference_start_ms, args.candidate_start_ms,
                    args.pcm_error)
    except (ValueError, OSError, wave.Error) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Compare live CC5 portamento and note transitions on a stock VL70-m and the FM-1."""

import argparse
import csv
from dataclasses import dataclass
from math import isfinite, log2
from pathlib import Path
from statistics import median
import sys
from tempfile import TemporaryDirectory
import wave

from measure_vl70m_insert_probe import pcm_frames
from probe_vl70m_flanger import Sequence


@dataclass(frozen=True)
class Patch:
    index: int
    name: str
    time: int
    transpose: int
    fingered: bool
    child_threshold: int


PATCHES = (Patch(39, "Box Bass", 16, 12, True, 1), Patch(132, "Trumpet!", 0, 0, False, 33),
           Patch(236, "BowedSaw", 57, 0, False, 0))
TRIALS = (("off", 0, 64, None), ("zero", 127, 0, None),
          ("short", 127, 8, None), ("factory", 127, None, None),
          ("long", 127, 96, None), ("change-held", 127, 96, 8))
FIELDS = ("patch", "case", "initial_cc5", "event", "note", "nominal_pitch_note", "time_ms")
TRIAL_MS = 3500


def verify_timing_words(cpu, execute, part_address, thresholds):
    """Check the H8 timing codes without assuming a DSP rate law."""
    primary_port, child_port = 0x400018, 0x400014
    for threshold in thresholds:
        cpu.write(0x204F37, threshold, 1)
        for note_flag in (0, 0x2000):
            cpu.write(0x20E97A, note_flag, 2)
            cpu.write(0x20E97F, 0x20, 1)
            cpu.write(0x20D90C, 0x8000, 2)
            for time in range(128):
                cpu.write(part_address + 0x61, time, 1)
                active = 0 < time and time >= threshold
                default = 0 if note_flag else 17
                primary = 24 + (time + 1) // 4 if time else default
                child = 16 + (threshold + 1) // 4 if threshold else default
                if active:
                    child = 17
                cpu.events.clear()
                execute(cpu, 0x3031E)
                if (cpu.events != [(primary_port, primary), (child_port, child)] or
                        cpu.read(0x20E9B8, 1) != active or cpu.read(0x20D90C, 2) != time):
                    raise ValueError(f"H8 portamento timing mismatch at CC5 {time}, threshold {threshold}, flag {note_flag}")
                cpu.events.clear()
                execute(cpu, 0x3031E)
                if cpu.events:
                    raise ValueError(f"H8 rewrote timing registers at unchanged CC5 {time}")
    print(f"Verified both timing words and duplicate-write suppression for {256 * len(thresholds):,} H8 cases.")


def verify_lane_crossfade(cpu, execute, part_address):
    """Isolate the Xfade Speed writer from the same-lane portamento path."""
    port = 0x40001A
    cpu.write(0x20E97F, 0x20, 1)
    for speed in range(128):
        cpu.write(0x204DF2, speed, 1)
        cpu.events.clear()
        execute(cpu, 0x23E7C)
        if cpu.events != [(port, speed // 2)]:
            raise ValueError(f"H8 Xfade Speed write mismatch at {speed}")
        for mode in range(3):
            cpu.write(0x20E98C, mode, 1)
            for lane in (0, 1):
                for time in (0, 96):
                    cpu.write(0x20E97E, lane, 1)
                    cpu.write(part_address + 0x61, time, 1)
                    cpu.events.clear()
                    execute(cpu, 0x2A0E2)
                    writes = [(port, min(10, speed // 2))] if mode != 2 and time == 0 else []
                    expected_lane = 1 if mode == 2 else lane ^ (time == 0)
                    if cpu.events != writes or cpu.read(0x20E97E, 1) != expected_lane:
                        raise ValueError(f"H8 crossfade mismatch at speed {speed}, mode {mode}, lane {lane}, time {time}")
    print("Verified the separate Xfade Speed and delay-lane path for 1,536 H8 cases.")


def verify_pedal_articulation(capture, rom, ram, patches, parts):
    from check_nrpn import CHANGE, PART, execute

    image = bytearray(rom)
    # Capture the real allocator's message in RAM without entering the RTOS.
    for entry in (0x20D50, 0x20FC4):
        image[entry:entry + 2] = b"\x54\x70"
    image = bytes(image)
    for patch in PATCHES[:2]:
        part, effects = parts[patch.index]
        element = patches[patch.index][-0x56B:]
        for previous_key in ("released", "pedal", "held"):
            for switch in (0, 127):
                cpu = capture(image, ram, effects)
                cpu.write(0x20E03A, 0, 1)
                cpu.write(0x205327, 0, 1)
                for address, data in ((PART, part), (0x204DAC, element)):
                    for offset, value in enumerate(data):
                        cpu.write(address + offset, value, 1)
                execute(cpu, 0x1F53E)
                cpu.write(0x20AC8D, 0, 1)
                cpu.write(0x20AC8E, 2, 1)
                cpu.write(0x204DAA, int(patch.fingered), 1)
                cpu.write(0x20E97A, 0, 2)

                def send(entry, first, second):
                    cpu.write(0x20E911, first, 1)
                    cpu.write(0x20E912, second, 1)
                    cpu.write(0x20AFBA, 0, 1)
                    execute(cpu, entry)
                    return cpu.read(0x20AFBA, 1) & 0xF0

                def note_on(key, glide, retrigger):
                    if send(0x1FC1A, key, 104) != 0x90:
                        raise ValueError(f"H8 did not select MIDI note {key}")
                    flags = cpu.read(0x20AFBC, 1) & 0x60
                    cpu.write(0x20E97F, flags, 1)  # Copy the note flags as in 029EC8.
                    execute(cpu, 0x2A0B0)
                    if flags != (0x20 if glide else 0) or (cpu.r[0] & 255) != retrigger:
                        raise ValueError(f"H8 articulation mismatch for {patch.name}, {previous_key}, CC65 {switch}")
                    cpu.write(0x20E97A, cpu.read(0x20E97A, 2) | 0x1000, 2)

                send(CHANGE, 65, 127)
                send(CHANGE, 5, 96)
                send(CHANGE, 64, 127 if previous_key == "pedal" else 0)
                note_on(52, not patch.fingered, True)
                if previous_key != "held":
                    status = send(0x1FD70, 52, 0)
                    if status != (0x80 if previous_key == "released" else 0):
                        raise ValueError(f"H8 sent an unexpected note-off status for {previous_key}")
                    if status == 0x80:
                        cpu.write(0x20E97A, cpu.read(0x20E97A, 2) & ~0x1000, 2)  # 029E4C
                send(CHANGE, 65, switch)
                send(CHANGE, 5, 8)
                execute(cpu, 0x3031E)
                if cpu.read(0x20E978, 2) != (0 if patch.fingered else 8):
                    raise ValueError(f"H8 changed the first note's glide flag after CC65 on {patch.name}")
                glide = bool(switch) and (not patch.fingered or previous_key == "held")
                note_on(59, glide, not glide or previous_key == "released")
    print("Verified 12 H8 note transitions with Hold 1, CC5 and CC65 in Full-time and Fingered modes.")


def trace_rom(research, output):
    from capture_factory_reverb import capture_class
    from check_nrpn import PART, execute
    from check_reverb_layout import patch_settings
    from pack_factory import factory_records, preset_tables

    analysis = research / "analysis"
    rom = (research / "vl70m_swapped.bin").read_bytes()
    patches = list(factory_records(rom))
    parts = list(patch_settings(rom))
    header_map = preset_tables(rom)[137:152]
    capture = capture_class(analysis)
    thresholds = sorted({record[-0x56B + 0x18B] for record in patches})
    verifier = capture(rom, b"", parts[0][1])
    verify_lane_crossfade(verifier, execute, PART)
    verify_timing_words(verifier, execute, PART, thresholds)
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    verify_pedal_articulation(capture, rom, ram, patches, parts)
    states = {}
    with output.open("w", newline="") as file:
        table = csv.writer(file, delimiter="\t", lineterminator="\n")
        table.writerow(("patch", "case", "event", "cc5", "effective_time", "lane", "child_active", "child_rate",
                        "dsp_400018", "dsp_400014"))
        for patch in PATCHES:
            part, effects = parts[patch.index]
            record = patches[patch.index]
            header = dict(zip(header_map, record[:15]))
            element = record[-0x56B:]
            key_shift = (element[0x3F] & 63) - (element[0x3F] & 64)
            if (part[0x61], part[8] - 64 + key_shift, header[0x0D], element[0x18B], record[:8].decode("ascii").rstrip()) != (
                    patch.time, patch.transpose, int(patch.fingered), patch.child_threshold, patch.name):
                raise ValueError(f"Unexpected ROM settings for {patch.name}")
            if effects[67:69] == b"\0\0" or effects[92] == 0:
                raise ValueError(f"{patch.name} has an insert that CC91, CC93 and CC94 cannot mute")
            if part[5] != 0:
                raise ValueError(f"{patch.name} must use mono articulation for note fallback")
            for case, enabled, time, changed in TRIALS:
                time = patch.time if time is None else time
                cpu = capture(rom, b"", effects)
                for offset, value in enumerate(part):
                    cpu.write(PART + offset, value, 1)
                cpu.write(0x204F37, element[0x18B], 1)
                cpu.write(0x20E98C, 1 - (element[0x2A0] & 1), 1)
                cpu.write(0x20E97E, 1, 1)
                cpu.write(0x20D90C, 0x8000, 2)
                cpu.write(0x20E9B8, 0, 1)
                stages = [("phrase-start", time), ("overlap", time)]
                if changed is not None:
                    stages.append(("cc5-change", changed))
                stages.append(("fallback", time if changed is None else changed))
                for event, current in stages:
                    # Supply the decoded time and note flags at the worker boundary.
                    cpu.write(PART + 0x61, current, 1)
                    armed = bool(enabled) and (event != "phrase-start" or header[0x0D] != 1)
                    cpu.write(0x20E97F, 0x20 if armed else 0, 1)
                    before = cpu.read(0x20E97E, 1)
                    effective = current if armed else 0
                    if event != "cc5-change":
                        execute(cpu, 0x2A0E2)
                    cpu.events.clear()
                    execute(cpu, 0x3031E)
                    lane = cpu.read(0x20E97E, 1)
                    active = cpu.read(0x20E9B8, 1)
                    if (lane != before ^ int(event != "cc5-change" and effective == 0) or
                            cpu.read(0x20E978, 2) != effective or active != (0 < effective and effective >= element[0x18B])):
                        raise ValueError(f"Unexpected H8 portamento state for {patch.name}, {case}, {event}")
                    writes = dict(cpu.events)
                    rate = cpu.read(0x20E9C2, 2)
                    states[patch.name, case, event] = (lane, rate)
                    table.writerow((patch.name, case, event, current, effective, lane, active, rate,
                                    writes.get(0x400018, ""), writes.get(0x400014, "")))
    return states


def generate(output, channel, native=None):
    sequence = Sequence(channel, 1)
    events = []
    rows = []
    for patch_index, patch in enumerate(PATCHES):
        bank, program = divmod(patch.index, 128)
        for trial_index, (case, enabled, time, changed) in enumerate(TRIALS):
            start = 200 + (patch_index * len(TRIALS) + trial_index) * TRIAL_MS
            time = patch.time if time is None else time
            messages = [
                (0, 0xB0, 120, 0), (10, 0xB0, 121, 0), (20, 0xB0, 0, 33),
                (30, 0xB0, 32, bank), (40, 0xC0, program),
                (250, 0xB0, 91, 0), (265, 0xB0, 93, 0), (280, 0xB0, 94, 0),
                (295, 0xB0, 65, enabled), (310, 0xB0, 5, time), (325, 0xB0, 2, 108),
                (500, 0x90, 52, 104), (1100, 0x90, 59, 104),
                (2200, 0x80, 59, 0), (3150, 0x80, 52, 0), (3200, 0xB0, 2, 0),
            ]
            markers = [(500, "phrase-start", 52), (1100, "overlap", 59), (2200, "fallback", 52)]
            if changed is not None:
                messages.insert(-3, (1550, 0xB0, 5, changed))
                markers.insert(-1, (1550, "cc5-change", 59))
            events.extend((start + t, bytes((status | sequence.channel, *values)))
                          for t, status, *values in messages)
            for t, event, note in markers:
                rows.append((patch.name, case, time, event, note, note + patch.transpose, start + t))
                cc5 = changed if changed is not None and event in ("cc5-change", "fallback") else time
                armed = bool(enabled) and (event != "phrase-start" or not patch.fingered)
                effective = cc5 if armed else 0
                child = int(0 < effective and effective >= patch.child_threshold)
                checks = (f"expect note {note}\nexpect portamento {int(armed)}\n"
                          f"expect child_glide_time {effective}\nexpect child_glide_active {child}\n")
                if native is not None:
                    lane, rate = native[patch.name, case, event]
                    checks += f"expect delay_lane {lane}\n"
                    if child:
                        checks += f"expect child_glide_rate {rate}\n"
                events.append((start + t + 36, checks))

    stop = 200 + len(PATCHES) * len(TRIALS) * TRIAL_MS + 250
    panel_time = 0
    with output.with_suffix(".panel.txt").open("w") as panel:
        if channel != 1:
            panel.write(f"tap GLO\nturn K1 {channel - 1}\nwait 30\n")
        panel.write("wav portamento.wav\n")
        for time, message in sorted(events, key=lambda event: event[0]):
            if time > panel_time:
                panel.write(f"wait {time - panel_time}\n")
            panel_time = time
            if isinstance(message, str):
                panel.write(message)
                continue
            sequence.event(time, message)
            panel_bytes = message if len(message) == 3 else message + b"\0"
            panel.write(f"midi TRS {panel_bytes.hex(' ').upper()}\n")
            panel_time = time + 2  # The host runner advances by 2 ms per MIDI command.
        panel.write(f"wait {stop - panel_time}\nwavstop\nexpect note 128\nexpect engine_failed 0\n")
    sequence.save(output, stop)
    with output.with_suffix(".tsv").open("w", newline="") as timings:
        table = csv.writer(timings, delimiter="\t", lineterminator="\n")
        table.writerow(FIELDS)
        table.writerows(rows)


def verify_pedal_audio(simulator):
    from check_fm1_reverb import record

    with TemporaryDirectory(prefix="fmpm-portamento-pedal-") as directory:
        for patch in PATCHES[:2]:
            bank, program = divmod(patch.index, 128)
            script = f"""wait 100
midi TRS B0 00 21
midi TRS B0 20 {bank:02X}
midi TRS C0 {program:02X} 00
wait 100
midi TRS B0 5B 00
midi TRS B0 5D 00
midi TRS B0 5E 00
midi TRS B0 02 6C
midi TRS B0 40 7F
midi TRS B0 41 7F
midi TRS B0 05 60
wait 50
wav wind.wav
midi TRS 90 34 68
wait 400
{{}}
wait 100
expect note 52
expect gate 1
midi TRS 90 3B 68
wait 500
expect note 59
expect portamento {{}}
wavstop
expect engine_failed 0
"""
            output = Path(directory)
            rate, overlap = record(simulator, output, "overlap", script.format("wait 2", 1))
            pedal_rate, pedal = record(simulator, output, "pedal",
                                       script.format("midi TRS 80 34 00", int(not patch.fingered)))
            handoff = rate // 2
            if rate != pedal_rate or len(overlap) != len(pedal) or overlap[:handoff] != pedal[:handoff]:
                raise ValueError(f"{patch.name} changed audio before the next note under Hold 1")
            expected_match = not patch.fingered
            if (overlap == pedal) != expected_match:
                raise ValueError(f"{patch.name} used the wrong articulation for a Hold 1 transition")
    print("Full-time glide matched physical overlap byte for byte. Fingered portamento started a new attack.")


def pitch(samples, rate, low, high):
    """Return the first convincing minimum of the normalized difference curve."""
    first, last = max(2, int(rate / high)), round(rate / low)
    width = len(samples) - last
    if width < last or not any(samples):
        return None, None
    baseline = samples[:width]
    cumulative = 0.0
    before, previous = 1.0, 1.0
    for lag in range(1, last + 1):
        error = sum((a - b) ** 2 for a, b in zip(baseline, samples[lag:lag + width]))
        cumulative += error
        current = error * lag / cumulative if cumulative else 1.0
        # Once both neighbors are known, later lags cannot change the first minimum.
        if lag > first and previous < 0.2 and previous <= before and previous < current:
            fraction = (before - current) / (2 * (before + current - 2 * previous))
            return rate / (lag - 1 + fraction), 1 - previous
        before, previous = previous, current
    return None, None


def sample_window(audio, center_ms, low, high, window_ms=60):
    rate = audio.getframerate()
    frames = round(rate * window_ms / 1000)
    start = round(center_ms * rate / 1000) - frames // 2
    if start < 0 or start + frames > audio.getnframes():
        raise ValueError(f"Recording does not cover the {center_ms:g} ms pitch window")
    audio.setpos(start)
    left = [a for a, _ in pcm_frames(audio.readframes(frames), audio.getsampwidth())]
    stride = max(1, round(rate / 11025))
    reduced = [sum(left[i:i + stride]) / stride for i in range(0, len(left) - stride + 1, stride)]
    return pitch(reduced, rate / stride, low, high)


def midi_frequency(note):
    return 440 * 2 ** ((note - 69) / 12)


def midi_note(hz):
    return 69 + 12 * log2(hz / 440)


def nominal_bounds(note):
    # A transposed model can still sound two octaves below its nominal pitch.
    return midi_frequency(note - 28), midi_frequency(note + 9)


def timing_rows(table):
    rows = csv.DictReader(table, delimiter="\t")
    if rows.fieldnames != list(FIELDS):
        raise ValueError("Expected the portamento probe timing TSV")
    return rows


def check_recording(audio):
    if audio.getnchannels() != 2 or audio.getsampwidth() not in (2, 3, 4):
        raise ValueError("Expected a stereo 16-, 24- or 32-bit integer PCM recording")


def measure(recording, timings, offset_ms, output):
    with wave.open(str(recording), "rb") as audio, timings.open(newline="") as table:
        check_recording(audio)
        report = csv.writer(output, delimiter="\t", lineterminator="\n")
        report.writerow((*FIELDS, "relative_ms", "pitch_hz", "estimated_midi_note", "periodicity"))
        for row in timing_rows(table):
            time = int(row["time_ms"]) + offset_ms
            bounds = nominal_bounds(int(row["nominal_pitch_note"]))
            for delta in (-100, -50, -20, 0, 20, 40, 65, 100, 150, 250, 350):
                hz, confidence = sample_window(audio, time + delta, *bounds)
                report.writerow((*row.values(), delta, *(
                    (f"{hz:.3f}", f"{midi_note(hz):.4f}", f"{confidence:.4f}")
                    if hz else ("", "", ""))))


def plateau(audio, time, note, offsets):
    notes = []
    low, high = nominal_bounds(note)
    # The difference detector needs room for two periods at the search floor.
    window = max(60, 2100 / low)
    for offset in offsets:
        hz, _ = sample_window(audio, time + offset, low, high, window)
        if hz is not None:
            notes.append(midi_note(hz))
    clusters = [[pitch_note for pitch_note in notes if abs(pitch_note - center) <= 0.4] for center in notes]
    strongest = max(clusters, key=len, default=[])
    if len(strongest) >= 2:
        return median(strongest)
    return None


def crossing(trace, level):
    # Require three consecutive measurements beyond the threshold. A gap in
    # the bracket could be a reattack, so do not interpolate across it.
    for i in range(1, len(trace) - 2):
        time, value = trace[i]
        before, previous = trace[i - 1]
        if previous is not None and previous < level and all(
            amount is not None and amount >= level for _, amount in trace[i:i + 3]
        ):
            return before + (time - before) * (level - previous) / (value - previous)
    return None


def transition(audio, time, end_note, semitones):
    before = plateau(audio, time, end_note - semitones, (-380, -320, -260, -200, -140, -80, -40))
    after = plateau(audio, time, end_note, (180, 260, 340, 420, 520, 640, 760))
    if before is None or after is None:
        return before, after, None, None, None, None, "unstable endpoint"
    if abs(after - before - semitones) > 1:
        return before, after, None, None, None, None, "unexpected pitch span"

    low = midi_frequency(min(before, after) - 2)
    high = midi_frequency(max(before, after) + 2)
    window = max(30, 4000 / low)
    trace = []
    for offset in range(-100, 821, 10):
        hz, _ = sample_window(audio, time + offset, low, high, window)
        progress = None if hz is None else (midi_note(hz) - before) / (after - before)
        trace.append((offset, progress))
    first, last = crossing(trace, 0.1), crossing(trace, 0.9)
    target_by = next((time for i, (time, _) in enumerate(trace[:-2]) if time >= 0 and all(
        value is not None and abs(value - 1) * abs(after - before) <= 0.5
        for _, value in trace[i:i + 3]
    )), None)
    if first is None or last is None or last < first:
        return before, after, first, last, None, target_by, "crossing unresolved"
    return before, after, first, last, last - first, target_by, "measured"


def compare(reference, candidate, timings, reference_start, candidate_start, output):
    fields = ("start_note", "end_note", "t10_ms", "t90_ms", "t10_to_t90_ms", "target_by_ms", "result")
    with wave.open(str(reference), "rb") as ref, wave.open(str(candidate), "rb") as cand, timings.open(newline="") as table:
        check_recording(ref)
        check_recording(cand)
        report = csv.writer(output, delimiter="\t", lineterminator="\n")
        report.writerow((*FIELDS, *(f"{prefix}_{field}" for prefix in ("reference", "candidate") for field in fields),
                         "duration_delta_ms"))
        for row in timing_rows(table):
            if row["event"] not in ("overlap", "fallback"):
                continue
            time = int(row["time_ms"])
            nominal = int(row["nominal_pitch_note"])
            semitones = 7 if row["event"] == "overlap" else -7
            reference_result = transition(ref, time + reference_start, nominal, semitones)
            candidate_result = transition(cand, time + candidate_start, nominal, semitones)
            old_ms, new_ms = reference_result[4], candidate_result[4]
            difference = None if old_ms is None or new_ms is None else new_ms - old_ms
            values = (*reference_result, *candidate_result, difference)
            report.writerow((*row.values(), *("" if value is None else f"{value:.2f}" if isinstance(value, float)
                                             else value for value in values)))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    generator = commands.add_parser("generate", help="Write the test MIDI, timing TSV and FM-1 panel replay")
    generator.add_argument("output", type=Path)
    generator.add_argument("--channel", type=int, choices=range(1, 17), default=1)
    generator.add_argument("--trace-research", type=Path, help="Record the corresponding H8 worker register writes")
    generator.add_argument("--simulator", type=Path, help="Check audio through Hold 1 and physical overlap")
    reader = commands.add_parser("measure", help="Report pitch before and after each transition")
    reader.add_argument("recording", type=Path)
    reader.add_argument("timings", type=Path)
    reader.add_argument("--start-ms", required=True, type=float, help="MIDI time zero in the WAV")
    pair = commands.add_parser("compare", help="Compare the time of held-note pitch transitions in two WAVs")
    pair.add_argument("reference", type=Path)
    pair.add_argument("candidate", type=Path)
    pair.add_argument("timings", type=Path)
    pair.add_argument("--reference-start-ms", required=True, type=float)
    pair.add_argument("--candidate-start-ms", required=True, type=float)
    args = parser.parse_args()
    try:
        if args.command == "generate":
            if args.output.suffix.lower() != ".mid":
                parser.error("Output filename must end with .mid")
            native = trace_rom(args.trace_research, args.output.with_suffix(".h8.tsv")) if args.trace_research else None
            generate(args.output, args.channel, native)
            if args.simulator:
                verify_pedal_audio(args.simulator.resolve())
        elif args.command == "measure":
            if not isfinite(args.start_ms):
                parser.error("Use a finite start offset")
            measure(args.recording, args.timings, args.start_ms, sys.stdout)
        else:
            if not all(map(isfinite, (args.reference_start_ms, args.candidate_start_ms))):
                parser.error("Use finite start offsets")
            compare(args.reference, args.candidate, args.timings, args.reference_start_ms, args.candidate_start_ms, sys.stdout)
    except (ValueError, OSError, wave.Error) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()

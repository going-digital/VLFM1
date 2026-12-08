#!/usr/bin/env python3
"""Count simulated PI32v2 instructions in the linked synth's audio path."""

import argparse
from bisect import bisect_right
from collections import Counter
from pathlib import Path
from struct import pack, unpack
import sys


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("simulator", type=Path, help="Local pi32v2-isa checkout")
    parser.add_argument("elf", type=Path, help="Linked FM-1 app ELF")
    parser.add_argument("--bank", type=int, choices=range(2), default=0)
    parser.add_argument("--program", type=int, default=0, help="Zero-based MIDI program number")
    parser.add_argument("--key", type=int, default=60, help="MIDI note number")
    parser.add_argument("--legato-key", type=int, help="Enable portamento and profile an overlapping note at this key")
    parser.add_argument("--breath", type=int, default=105, help="MIDI breath CC2 value")
    parser.add_argument("--pan", type=int, help="Send this CC10 value before note-on")
    parser.add_argument("--frames", type=int, default=8)
    parser.add_argument("--hotspots", action="store_true", help="Show the busiest functions during render")
    mix = parser.add_mutually_exclusive_group()
    mix.add_argument("--reverb", action="store_true", help="Include the stereo factory reverb mixer")
    mix.add_argument("--callback", action="store_true", help="Profile the FM-1 audio callback and its enabled effects")
    parser.add_argument("--queued-midi", action="store_true",
                        help="Send TRS MIDI through the queue and render all frames in a single callback")
    parser.add_argument("--preceding-program", type=int, action="append", default=[], metavar="PROGRAM",
                        help="Queue this zero-based program before the final selection in the same bank. Repeat for a burst.")
    parser.add_argument("--warmup-frames", type=int, default=0,
                        help="Render idle frames before measuring queued MIDI")
    parser.add_argument("--settle-blocks", type=int, default=0,
                        help="Render this many held-note blocks after the attack before measuring the next callback")
    parser.add_argument("--pcm", type=Path, help="Save float32 audio, stereo with --reverb or --callback")
    args = parser.parse_args()
    if any(not 0 <= value < 128 for value in (args.program, args.key, args.breath)):
        parser.error("Program, key and breath must be MIDI values from 0 to 127")
    if args.pan is not None and not 0 <= args.pan < 128:
        parser.error("Pan must be a MIDI value from 0 to 127")
    if args.legato_key is not None and (not 0 <= args.legato_key < 128 or args.legato_key == args.key):
        parser.error("The legato MIDI key must be 0–127 and differ from the first key")
    if not 1 <= args.frames <= 256:
        parser.error("Expected 1–256 frames")
    if args.queued_midi and not args.callback:
        parser.error("--queued-midi requires --callback")
    if args.preceding_program and not args.queued_midi:
        parser.error("--preceding-program requires --queued-midi")
    if any(not 0 <= program < 128 for program in args.preceding_program):
        parser.error("Preceding programs must be MIDI values from 0 to 127")
    if not 0 <= args.warmup_frames <= 256 or (args.warmup_frames and not args.queued_midi):
        parser.error("--warmup-frames requires --queued-midi and accepts 0–256 frames")
    if args.settle_blocks < 0 or (args.settle_blocks and not args.queued_midi):
        parser.error("--settle-blocks needs a nonnegative count and --queued-midi")

    sys.path.insert(0, str(args.simulator.resolve() / "tools" / "llvm"))
    from sim import CPU, STACK_TOP, read_exec

    cpu = CPU()
    image = args.elf.read_bytes()
    symbols = cpu.load_elf(image)
    elf_symbols = read_exec(image)["symbols"] if args.queued_midi or args.hotspots else ()
    state = symbols["fmpm_voice"]
    scratch = symbols["fmpm_patch_scratch"]
    # Place output below the simulator call stack in unused RAM. This is
    # scratch in the simulator, not an address used by the device app.
    samples = STACK_TOP - 0x3000
    stereo = samples + 0x1000
    if symbols["_pool_end"] > samples:
        parser.error("The linked voice pool overlaps the simulator's output scratch")
    if args.reverb and "fmpm_mix_reverb" not in symbols:
        parser.error("Use an ELF built with --reverb-bank")

    def call(name, *words):
        if len(words) > 4:
            cpu.mem.write(cpu.sp, pack(f"<{len(words) - 4}I", *words[4:]))
        before = cpu.steps
        result, _ = cpu.call(symbols[name], words[:4], limit=50_000_000)
        return result, cpu.steps - before

    messages = [(0xB0, 2, args.breath)]
    if args.pan is not None:
        messages.append((0xB0, 10, args.pan))
    if args.legato_key is not None:
        messages.extend(((0xB0, 65, 127), (0xB0, 5, 16)))
    messages.append((0x90, args.key, 96))

    call("app_init")
    if args.queued_midi:
        if args.warmup_frames:
            call("app_render", stereo, args.warmup_frames, 4096)
        ring_bytes = next((size for name, _, size, *_ in elf_symbols if name == "midi_in_q"), 0)
        if not ring_bytes or not all(name in symbols for name in ("mi_r", "mi_w", "fmpm_display")):
            parser.error("Use a linked FM-1 ELF with MIDI ring and panel state symbols")

        def read_word(name):
            return unpack("<I", cpu.mem.read(symbols[name], 4))[0]

        def render_queued(packets, key):
            write = read_word("mi_w")
            if read_word("mi_r") != write or len(packets) > ring_bytes // 4:
                raise SystemExit("Expected enough room in an empty MIDI input ring.")
            # fm1-base shares USB-MIDI event words between USB and TRS. Cable 1 marks TRS.
            for status, first, second in packets:
                word = (second << 24) | (first << 16) | (status << 8) | 0x10 | (status >> 4)
                cpu.mem.write(symbols["midi_in_q"] + (write * 4) % ring_bytes, pack("<I", word))
                write = (write + 1) & 0xffffffff
            cpu.mem.write(symbols["mi_w"], pack("<I", write))
            _, count = call("app_render", stereo, args.frames, 4096)
            if read_word("mi_r") != write:
                raise SystemExit("The audio callback did not drain the queued TRS packets.")
            # fmpm_panel_view starts with a nine-byte name, then seven one-byte fields.
            bank, program, _, breath, note, port, failed = cpu.mem.read(symbols["fmpm_display"] + 9, 7)
            if failed or (bank, program, breath, note, port) != (args.bank, args.program, args.breath, key, 2):
                raise SystemExit(f"Unexpected callback state: bank {bank}, program {program}, "
                                 f"breath {breath}, note {note}, port {port}, engine error {failed}")
            return count

        packets = [(0xB0, 0, 33), (0xB0, 32, args.bank)]
        packets.extend((0xC0, program, 0) for program in args.preceding_program)
        packets.append((0xC0, args.program, 0))
        packets.extend(messages)
        if len(packets) > 32:
            parser.error("The program burst and note setup must fit in the callback's 32-packet input limit")
        if args.legato_key is not None or args.settle_blocks:
            count = render_queued(packets, args.key)
            print(f"Lead-in with program change and note-on took {count:,} simulated instructions.")
            for _ in range(args.settle_blocks):
                render_queued([], args.key)
            packets = [] if args.legato_key is None else [(0x90, args.legato_key, 96)]
    else:
        result, select_count = call("fmpm_synth_select", state, args.bank, args.program, scratch)
        if result:
            raise SystemExit(f"Could not select the factory patch ({result})")
        inputs_count = 0
        for message in messages:
            result, count = call("fmpm_synth_message", state, *message, scratch)
            if result:
                raise SystemExit(f"Synth rejected the MIDI message ({result})")
            inputs_count += count

        if args.legato_key is not None:
            result, _ = call("fmpm_synth_render", state, samples, 32)
            if result:
                raise SystemExit(f"Synth failed to render the legato lead-in ({result})")
            result, legato_count = call("fmpm_synth_message", state, 0x90, args.legato_key, 96, scratch)
            if result:
                raise SystemExit(f"Synth rejected the overlapping note ({result})")
            print(f"Overlapping note-on took {legato_count:,} simulated instructions.")

        if args.reverb or (args.callback and "fmpm_mix_reverb" in symbols):
            _, setup_count = call("fmpm_mix_reverb", samples, stereo, 0)
            print(f"Reverb setup took {setup_count:,} simulated instructions.")

    visited = Counter()
    if args.hotspots:
        step = cpu.step

        def record_step():
            visited[cpu.pc] += 1
            step()

        cpu.step = record_step

    synth_count = mix_count = 0
    if args.queued_midi:
        key = args.key if args.legato_key is None else args.legato_key
        synth_count = render_queued(packets, key)
    else:
        chunk_size = 64 if args.reverb or args.callback else args.frames
        for frame in range(0, args.frames, chunk_size):
            chunk = min(chunk_size, args.frames - frame)
            if args.callback:
                _, count = call("app_render", stereo + frame * 8, chunk, 4096)
                synth_count += count
                continue
            result, count = call("fmpm_synth_render", state, samples + frame * 4, chunk)
            if result:
                raise SystemExit(f"Synth failed to render ({result})")
            synth_count += count
            if args.reverb:
                _, count = call("fmpm_mix_reverb", samples + frame * 4, stereo + frame * 8, chunk)
                mix_count += count
    channels = 2 if args.reverb or args.callback else 1
    words = args.frames * channels
    rendered = cpu.mem.read(stereo if channels == 2 else samples, words * 4)
    if args.callback:
        waveform = [word / 8388607 for word in unpack(f"<{words}i", rendered)]
        rendered = pack(f"<{words}f", *waveform)
    else:
        waveform = unpack(f"<{words}f", rendered)
    if args.pcm:
        args.pcm.write_bytes(rendered)
    if args.queued_midi:
        print(f"One audio callback drained {len(packets)} TRS MIDI packets and rendered {args.frames} frames.")
    else:
        print(f"Program selection took {select_count:,} simulated instructions. "
              f"Initial MIDI controls and note-on took {inputs_count:,}.")
    total = synth_count + mix_count
    print(f"{total:,} simulated instructions for {args.frames} frames "
          f"({total / args.frames:,.0f} per frame), peak {max(map(abs, waveform)):.6f}")
    if args.reverb:
        print(f"Reverb and stereo mix: {mix_count / args.frames:,.0f} simulated instructions per frame.")
    print(f"Audio budget at 360 MHz and 44.1 kHz is {360_000_000 / 44_100:,.0f} clock cycles per frame.")
    if args.hotspots:
        functions = sorted((start, start + size, name)
                           for name, start, size, _, kind, _, _ in elf_symbols
                           if kind == 2 and size != 0)
        starts = [begin for begin, _, _ in functions]
        counts = Counter()
        for address, occurrences in visited.items():
            index = bisect_right(starts, address) - 1
            name = functions[index][2] if index >= 0 and address < functions[index][1] else "(unmapped)"
            counts[name] += occurrences
        for name, occurrences in counts.most_common(10):
            print(f"  {occurrences:8,}  {name}")


if __name__ == "__main__":
    main()

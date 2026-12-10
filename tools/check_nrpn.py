#!/usr/bin/env python3
"""Compare FM-1 MIDI parameter handling with the VL70-m H8 controller."""

import argparse
import ctypes
import os
from pathlib import Path
import subprocess
import tempfile

from capture_factory_reverb import capture_class
from check_fm1_reverb import record
from check_reverb_layout import patch_settings
from pack_factory import factory_records


PROJECT = Path(__file__).resolve().parent.parent
PART = 0x204D14
CHANGE = 0x20520
INIT_PARAMETERS = 0x23740
PARAMETERS = {
    0x08: 0x15, 0x09: 0x16, 0x0A: 0x17, 0x20: 0x18, 0x21: 0x19, 0x22: 0x69,
    0x30: 0x6A, 0x31: 0x6B, 0x63: 0x1A, 0x64: 0x1B, 0x66: 0x1C,
}
CHECKED_PART = (*PARAMETERS.values(), 0x23, 0x68)
WRAPPER = """#include "performance.h"
#include <string.h>
static struct fmpm_performance state;
void reset(const uint8_t *part) {
    memset(&state, 0, sizeof(state));
    memcpy(state.preset.part, part, sizeof(state.preset.part));
    state.preset.header[0x0a] = 2;
    state.rpn[0] = state.rpn[1] = 127;
    state.active_note = 128;
}
unsigned change(uint8_t cc, uint8_t value) {
    return fmpm_performance_message(&state, 0xb0, cc, value, 0).part_parameter;
}
unsigned message(uint8_t status, uint8_t first, uint8_t second) {
    return fmpm_performance_message(&state, status, first, second, 0).type == FMPM_CONTROL;
}
unsigned channel_mode(uint8_t cc, uint8_t value) {
    struct fmpm_event event = fmpm_performance_message(&state, 0xb0, cc, value, 0);
    return event.type == FMPM_SILENCE ? 1 : event.type == FMPM_RELEASE ? 2 : 0;
}
unsigned read_part(unsigned index) { return state.preset.part[index]; }
unsigned read_source(unsigned index) { return state.sources[index]; }
unsigned read_misc(unsigned index) { return state.preset.extra[index]; }
unsigned read_element(unsigned index) { return state.preset.element[index]; }
unsigned voice_edit(const uint8_t *frame, size_t size) {
    struct fmpm_voice_edit edit;
    return fmpm_voice_edit_message(frame, size, &edit) &&
           fmpm_performance_voice_edit(&state, edit);
}
unsigned active_note(void) { return state.active_note; }
unsigned program_requested(uint8_t program) {
    return fmpm_performance_message(&state, 0xc0, program, 0, 0).type == FMPM_INVALID_PATCH;
}
unsigned expression_is_breath(uint8_t mode) {
    state.preset.element[0x0a] = mode;
    return fmpm_expression_is_breath(&state.preset);
}
unsigned selection(void) { return state.parameter_kind; }
unsigned play(uint8_t key, uint8_t velocity, uint8_t keyboard) {
    struct fmpm_event event = keyboard ? fmpm_performance_keyboard_note(&state, key, velocity, true)
        : fmpm_performance_message(&state, 0x90, key, velocity, 0);
    return event.type == FMPM_NOTE ? event.velocity : 0;
}
int note_detune(uint8_t key, int16_t fine, int8_t coarse) {
    state.fine_tuning = fine;
    state.coarse_tuning = coarse;
    struct fmpm_event event = fmpm_performance_message(&state, 0x90, key, 96, 0);
    return event.type == FMPM_NOTE ? event.detune : 32768;
}
"""


def compile_controller(directory):
    source = directory / "wrapper.c"
    source.write_text(WRAPPER)
    target = directory / "controller.so"
    firmware = PROJECT / "firmware"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-shared", "-fPIC", "-I", firmware,
                    source, *(firmware / name for name in ("performance.c", "internal_voice.c", "preset.c", "patch_bank.c")),
                    "-o", target], check=True)
    library = ctypes.CDLL(str(target))
    library.reset.argtypes = [ctypes.c_char_p]
    library.change.argtypes = [ctypes.c_uint8, ctypes.c_uint8]
    library.message.argtypes = [ctypes.c_uint8, ctypes.c_uint8, ctypes.c_uint8]
    library.channel_mode.argtypes = [ctypes.c_uint8, ctypes.c_uint8]
    library.read_part.argtypes = [ctypes.c_uint]
    library.read_source.argtypes = [ctypes.c_uint]
    library.read_misc.argtypes = [ctypes.c_uint]
    library.read_element.argtypes = [ctypes.c_uint]
    library.voice_edit.argtypes = [ctypes.c_char_p, ctypes.c_size_t]
    library.expression_is_breath.argtypes = [ctypes.c_uint8]
    library.play.argtypes = [ctypes.c_uint8, ctypes.c_uint8, ctypes.c_uint8]
    library.note_detune.argtypes = [ctypes.c_uint8, ctypes.c_int16, ctypes.c_int8]
    library.note_detune.restype = ctypes.c_int
    library.active_note.argtypes = []
    library.program_requested.argtypes = [ctypes.c_uint8]
    library.reset.restype = None
    for function in (library.change, library.message, library.channel_mode, library.read_part, library.read_source,
                     library.expression_is_breath, library.selection, library.play, library.active_note,
                     library.program_requested, library.read_misc, library.read_element, library.voice_edit):
        function.restype = ctypes.c_uint
    return library


def execute(cpu, entry, *, limit=10_000):
    cpu.pc = entry
    cpu.r[7] = 0x20F900
    cpu.call_depth = 0
    for _ in range(100):
        try:
            cpu.run(limit=limit)
            return
        except ValueError as error:
            address, _, reason = str(error).partition(": ")
            if not reason.startswith("unsupported") or not cpu.extend_opcode(int(address, 16)):
                raise
    raise RuntimeError(f"H8 instruction extension limit at {entry:06x}")


def compare(capture, rom, ram, library, part, effects, messages):
    cpu = capture(rom, ram, effects)
    for offset, value in enumerate(part):
        cpu.write(PART + offset, value, 1)
    execute(cpu, INIT_PARAMETERS)
    library.reset(bytes(part))
    for position, (cc, value) in enumerate(messages):
        cpu.write(0x20E911, cc, 1)
        cpu.write(0x20E912, value, 1)
        execute(cpu, CHANGE)
        library.change(cc, value)
        if library.selection() != cpu.read(0x20E03F, 1):
            raise ValueError(f"Parameter selection differs at message {position}, CC{cc} {value}")
        for offset in CHECKED_PART:
            actual = library.read_part(offset)
            expected = cpu.read(PART + offset, 1)
            if actual != expected:
                raise ValueError(f"Part offset {offset:02x} after CC{cc} {value}: C {actual}, H8 {expected}")
    return len(messages)


def compare_note_tuning(capture, rom, ram, library, part, effects):
    cpu = capture(rom, ram, effects)
    element = next(iter(factory_records(rom)))[-0x56b:]
    assert element[0x41] == 0  # Compare tuning independently of random pitch.
    for address, data in ((0x204DAC, element), (0x20E39C, rom[0xEB5B2:0xEB5B2 + len(element)])):
        for index, value in enumerate(data):
            cpu.write(address + index, value, 1)

    def compare_note(key, fine=0, coarse=0):
        for index, value in enumerate(part):
            cpu.write(PART + index, value, 1)
        cpu.pc, cpu.r[7], cpu.call_depth = 0x20B5C, 0x20F900, 0
        cpu.setword(0, key)
        cpu.write(0x20F904, 0x20F950, 4)
        cpu.write(0x20E042, fine, 2)
        cpu.write(0x20E044, coarse, 2)
        cpu.run(stop_at=0x20C1A)
        expected = ctypes.c_int16(cpu.read(0x20F950, 2)).value
        library.reset(bytes(part))
        actual = library.note_detune(key, fine, coarse)
        if actual != expected:
            raise ValueError(f"Note {key} detune with fine {fine}, coarse {coarse}: C {actual}, H8 {expected}")

    for value in range(256):
        part[9:11] = bytes(divmod(value, 16))
        compare_note(60)
    for note_class in range(12):
        for cents in range(-64, 64):
            part[0x3A:0x46] = bytes((64,)) * 12
            part[0x3A + note_class] = 64 + cents
            part[8] = 52 if cents % 2 else 88
            part[9:11] = bytes(divmod((cents * 17) % 256, 16))
            shift = part[8] - 64
            compare_note((note_class - shift) % 12 + 60, -cents, 17)
            # A negative part-shifted key wraps to an unsigned byte in the ROM.
            compare_note((note_class - (shift & 255)) % 12, cents, cents % 49 - 24)
    print("256 part detune and 3,072 note-class tuning cases matched the H8 note worker.")


def compare_channel_modes(capture, rom, ram, library, part, effects):
    image = bytearray(rom)
    marker = 0x20F7F0
    # Record which original handler the CC dispatch calls. Stub the voice reset
    # and key release so the comparison needs no DSP or mutable keyboard table.
    for entry, action in ((0x1F53E, 1), (0x1F67A, 2)):
        image[entry:entry + 10] = b"\xf8" + bytes((action,)) + b"\x6a\xa8" + marker.to_bytes(4, "big") + b"\x54\x70"
    image[0x20DBC:0x20DBE] = b"\x54\x70"
    cpu = capture(bytes(image), ram, effects)
    for offset, value in enumerate(part):
        cpu.write(PART + offset, value, 1)
    count = 0
    for mode in (0, 1):
        part[5] = mode
        for cc in (120, 123, 124, 125, 126, 127):
            for value in range(128):
                cpu.write(PART + 5, mode, 1)
                cpu.write(marker, 0, 1)
                cpu.write(0x20E911, cc, 1)
                cpu.write(0x20E912, value, 1)
                execute(cpu, CHANGE)
                library.reset(bytes(part))
                library.play(60, 96, 0)
                action = library.channel_mode(cc, value)
                if (action, library.read_part(5)) != (cpu.read(marker, 1), cpu.read(PART + 5, 1)):
                    raise ValueError(f"Channel mode differs at initial mode {mode}, CC{cc} {value}")
                count += 1
    print(f"Matched the H8 mode and note dispatch for all {count:,} channel-mode cases.")


def check_native_decay(capture, rom, ram, effects):
    cpu = capture(rom, ram, effects)
    rate_addresses = (0x20D83A, 0x20D88A)
    rates = (0x1234, 0x2345)
    for address, rate in zip(rate_addresses, rates):
        cpu.write(address, rate, 2)
    for value in range(128):
        cpu.write(PART + 0x1B, value, 1)
        execute(cpu, 0x2D22C)
        if tuple(cpu.read(address, 2) for address in rate_addresses) != rates:
            raise ValueError(f"The H8 updated held decay rates after offset {value}")

        # Model key and event key can differ after the patch folds the note.
        key = 60
        cpu.write(0x20E97C, key, 1)
        cpu.write(0x20E97D, key + 12, 1)
        cpu.write(0x20CC46 + key, value, 1)
        cpu.write(0x20D2C6 + key, 127 - value, 1)
        execute(cpu, 0x2D02E)
        targets = cpu.read(0x20D846, 4), cpu.read(0x20D896, 4)
        if targets != (value * (value + 131) * 32768, (127 - value) * 258 * 32768):
            raise ValueError(f"The H8 legato sustain targets differed at level {value}")
        if tuple(cpu.read(address, 2) for address in rate_addresses) != rates:
            raise ValueError(f"The H8 changed decay rates at legato sustain level {value}")
    print("Verified all 128 H8 decay offsets and legato sustain levels.")


def check_release(simulator, directory):
    phrase = """wait 60
wav wind.wav
midi TRS B0 5B 00
midi TRS B0 5E 00
midi TRS B0 02 70
midi TRS 90 3C 60
wait 250
midi TRS B0 63 01
midi TRS B0 62 66
{}
wait 250
midi TRS 80 3C 00
wait 400
wavstop
expect engine_failed 0
"""
    rate, nrpn = record(simulator, directory, "nrpn-release", phrase.format("midi TRS B0 06 7F"))
    direct_rate, direct = record(simulator, directory, "cc72-release", phrase.format("midi TRS B0 48 7F"))
    neutral_rate, neutral = record(simulator, directory, "neutral-release", phrase.format("midi TRS B0 06 40"))
    release_start = rate * 530 // 1000
    if (rate != direct_rate or rate != neutral_rate or nrpn != direct
            or not nrpn[release_start:] or nrpn[release_start:] == neutral[release_start:]):
        raise ValueError("A release offset sent during a held note must change its tail and match CC72")
    print("A live release edit over TRS changed the note's tail and matched CC72 sample for sample.")


def check_decay(simulator, directory):
    phrase = """wait 60
midi TRS B0 5B 00
midi TRS B0 5E 00
midi TRS B0 02 70
wav wind.wav
midi TRS 90 3C 60
wait 140
midi TRS B0 63 01
midi TRS B0 62 64
midi TRS B0 06 {}
wait 350
midi TRS 80 3C 00
wait 500
midi TRS 90 3C 60
wait 650
midi TRS 80 3C 00
wait 300
midi TRS C0 00 00
midi TRS B0 5B 00
midi TRS B0 5E 00
wait 100
midi TRS 90 3C 60
wait 650
midi TRS 80 3C 00
wait 300
wavstop
expect engine_failed 0
"""
    rate, edited = record(simulator, directory, "nrpn-decay", phrase.format("7F"))
    neutral_rate, neutral = record(simulator, directory, "neutral-decay", phrase.format("40"))
    second_note = rate  # The second Note On is scheduled at 1,000 ms.
    second_release = rate * 1650 // 1000
    if (rate != neutral_rate or edited[:second_note] != neutral[:second_note] or
            edited[second_note:second_release] == neutral[second_note:second_release]):
        raise ValueError("A held-note decay edit must take effect on the next retrigger")
    print("A live decay edit preserved the current note and changed the next retrigger.")
    recalled_note = rate * 2050 // 1000
    if len(edited) <= recalled_note or edited[recalled_note:] != neutral[recalled_note:]:
        raise ValueError("Factory recall must restore the neutral decay offset")
    print("Same-program recall restored the unedited decay sample for sample.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="Local VL70-m reverse engineering checkout")
    parser.add_argument("--simulator", type=Path, help="FM-1 panel simulator built with --host")
    args = parser.parse_args()
    rom = (args.research / "vl70m_swapped.bin").read_bytes()
    part, effects = next(patch_settings(rom))
    analysis = args.research / "analysis"
    ram = (analysis / "research" / "meg" / "density_recovery" / "case_0.ram").read_bytes()
    capture = capture_class(analysis)
    image = bytearray(rom)
    # Suppress outbound notifications and the controller-reset note dispatch.
    # The original parameter handlers, limits, and RAM writes still execute.
    for entry in (0x20FC4, 0x20300):
        image[entry:entry + 2] = b"\x54\x70"
    image = bytes(image)

    sweep = [(98, 0x08), (6, 127), (99, 1)]
    for lsb in PARAMETERS:
        sweep.append((98, lsb))
        sweep.extend((6, value) for value in range(128))
        sweep.extend(((96, 127), (97, 0), (38, 23)))
    selectors = [(99, 1), (98, 0x20), (6, 76), (101, 0), (6, 71), (100, 0), (6, 9),
                 (98, 0x30), (6, 82), (121, 0), (6, 54), (99, 2), (6, 1),
                 (99, 1), (98, 0x7F), (6, 1), (101, 127), (100, 127), (6, 0),
                 (101, 0), (100, 0), (6, 2), (121, 0), (6, 0)]

    with tempfile.TemporaryDirectory(prefix="fmpm-nrpn-") as folder:
        controller = compile_controller(Path(folder))
        messages = compare(capture, image, ram, controller, part, effects, sweep)
        for offset in (None, 0x2F, 0x30):
            candidate = bytearray(part)
            if offset is not None:
                candidate[offset] = 0
            messages += compare(capture, image, ram, controller, candidate, effects, selectors)
        print(f"{messages:,} MIDI updates matched the H8 controller across all 11 supported NRPNs.")
        compare_channel_modes(capture, image, ram, controller, bytearray(part), effects)
        compare_note_tuning(capture, rom, ram, controller, bytearray(part), effects)
        check_native_decay(capture, rom, ram, effects)
        if args.simulator:
            check_release(args.simulator.resolve(), Path(folder))
            check_decay(args.simulator.resolve(), Path(folder))


if __name__ == "__main__":
    main()

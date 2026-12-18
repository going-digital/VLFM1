#!/usr/bin/env python3
"""Verify runtime effect controls against native coefficient captures."""

import argparse
import ctypes as C
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory

from capture_factory_delay import (
    CROSS_DELAY, DELAY_LCR, DELAY_LR, ECHO, check_lcr_taps, words,
)
from capture_factory_reverb import capture_class
from check_delay_lr import Configuration, StereoConfiguration, Float2
from capture_factory_modulation import live_mixer
from check_fm1_compressor import Config as Compressor
from check_fm1_exciter import ExciterConfig as Exciter
from check_nrpn import execute
from check_reverb_layout import patch_settings
from build_fm1 import MEG_AMP_SETTINGS, MEG_DRIVE_SETTINGS


ROOT = Path(__file__).resolve().parents[1]
WORD_BUFFER = C.c_uint16 * 56
POINTER = C.POINTER(C.c_uint8)


def compare_parameters(research, library):
    rom = (research / "vl70m_swapped.bin").read_bytes()
    analysis = research / "analysis"
    memory = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    capture = capture_class(analysis)
    records = [record for _, record in patch_settings(rom)]
    variation_types = (DELAY_LCR, DELAY_LR, ECHO, CROSS_DELAY)
    controls = {
        5: ((74, range(53)), (75, range(34, 61)), (52, (1, 31, 64, 99, 127)),
            (54, range(128)), (56, range(1, 11))),
        6: ((74, range(53)), (75, range(34, 61)), (52, (1, 31, 64, 99, 127)),
            (54, range(1, 11))),
        7: ((74, (0, 31, 52)), (75, (34, 52, 60)), (46, (1, 64, 127)),
            (50, (1, 64, 127)), (52, range(1, 11)), (58, (0, 1, 25, 91, 127))),
        8: ((74, (0, 31, 52)), (75, (34, 52, 60)), (48, (1, 64, 127)),
            (52, range(1, 11)), (50, range(3))),
    }
    for kind in variation_types:
        stock = [record for record in records if record[41:43] == bytes((kind, 0))]
        for record in stock:
            compare(library, capture, rom, memory, record)
        cases = 0
        for offset, values in controls[kind]:
            for value in values:
                settings = bytearray(stock[0])
                settings[offset] = value
                compare(library, capture, rom, memory, settings)
                cases += 1
        addresses = (43, 47, 53, 55) if kind == ECHO else (43, 45) if kind == CROSS_DELAY else (43, 45, 47, 49)
        maximum = 3550 if kind in (ECHO, CROSS_DELAY) else 7150
        for offset in addresses:
            for value in (1, 115, 2251, maximum):
                settings = bytearray(stock[0])
                settings[offset:offset + 2] = bytes(divmod(value, 128))
                compare(library, capture, rom, memory, settings)
                cases += 1
        print(f"Variation {kind}: {len(stock)} factory records and {cases} edited settings")
    for balance in range(128):
        codes = (C.c_uint8 * 2)()
        library.fmpm_delay_mix_codes(balance, codes)
        expected = rom[0xC6670 + balance], min(255, rom[0xC6670 + 128 - balance] + 16)
        assert tuple(codes) == expected


def compare(library, capture, rom, memory, effects):
    cpu = capture(rom, memory, effects)
    cpu.execute()
    coefficients, delays = words(cpu.writes)
    dry, wet = Float2(.5, .25), Float2(.25, .5)
    kind = effects[41]
    variation = (C.c_uint8 * 39).from_buffer_copy(effects[41:80])
    if kind in (DELAY_LCR, DELAY_LR):
        config, expected = Configuration(), Configuration()
        assert library.fmpm_delay_lr_parameters(C.byref(config), variation, dry, wet) == 0
        expected.input_right = 1
        expected.direct[0][0], expected.direct[1][1] = dry
        expected.taps[0][1], expected.taps[1][2] = wet
        if kind == DELAY_LCR:
            taps = check_lcr_taps(effects, delays)
            expected.feedback_age[:] = taps["feedback"] + 1, taps["right"] + 6
            expected.output_age[:] = taps["left"] + 6, taps["center"] + 6
            library.fmpm_delay_lcr_native_filters(C.byref(expected), WORD_BUFFER(*coefficients), wet)
        else:
            f1, f2, l, r = [delays[slot - 0x1c] for slot in (0x1c, 0x24, 0x1d, 0x27)]
            expected.feedback_age[:] = f1 + 1, f2 + 1
            expected.output_age[:] = l + 6, r + 6
            library.fmpm_delay_lr_native_filters(C.byref(expected), WORD_BUFFER(*coefficients))
        assert bytes(config) == bytes(expected), (kind, list(variation))
        return

    config = StereoConfiguration()
    assert library.fmpm_delay_stereo_parameters(C.byref(config), variation, dry, wet) == 0
    echo = kind == ECHO
    hp = 0x56 if echo else 0x54
    lp = 0x3d if echo else 0x45
    # The third high-pass coefficient and LPF pole use different slots.
    if echo:
        low_slots = lp, lp + 1, lp + 2
    else:
        low_slots = lp, lp + 1, lp - 1

    def signed(slot):
        return C.c_int16(coefficients[slot - 0x38]).value

    expected_high = tuple(signed(slot) / 8192 for slot in (hp + 1, hp + 2, hp))
    expected_low = tuple(signed(slot) / 16384 for slot in low_slots)
    for values in config.input_filter:
        assert tuple(values[0]) == expected_high and tuple(values[1]) == expected_low
    positions = (43, 47, 53, 55) if echo else (43, 45)
    taps = [(128 * effects[pos] + effects[pos + 1]) * 441 // 100 for pos in positions]
    offsets = ((taps[0], 16384 + taps[1], taps[2], 16384 + taps[3]) if echo else
               (16384 + taps[0], taps[1], 0, 0))
    assert tuple(config.read_offset) == offsets
    left, right = (0x52, 0x5a) if echo else (0x69, 0x6d)
    for side, slot in enumerate((left, right)):
        assert config.feedback[side][side ^ (not echo)] == (signed(slot) >> 6) / 512
    if echo:
        assert config.taps[0][1] == config.taps[1][2] == (effects[58] ** 2 * 512 // 16129) / 512


class Tremolo(C.Structure):
    _fields_ = [("increment", C.c_uint32)] + [
        (field, C.c_float) for field in ("bias", "keep", "step", "midpoint", "depth", "output")
    ] + [("highpass", C.c_float * 3), ("lowpass", C.c_float * 3)]


def compare_controls(research, library):
    rom = (research / "vl70m_swapped.bin").read_bytes()
    analysis = research / "analysis"
    memory = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    capture = capture_class(analysis)
    seeds = {}
    for part, effects in patch_settings(rom):
        if effects[41] in (70, 81, 83):
            seeds.setdefault(effects[41], (part, effects))

    def upload(algorithm, edits):
        part, source = seeds[algorithm]
        effects = bytearray(source)
        for index, value in edits.items():
            effects[index] = value
        cpu = live_mixer(capture, rom, memory, part, effects)
        execute(cpu, 0x5090)
        execute(cpu, 0x536E)
        return cpu.writes

    for code in range(128):
        native = upload(70, {44: code})
        tremolo = Tremolo()
        library.fmpm_tremolo_rate(C.byref(tremolo), code)
        assert tremolo.increment == native[22, 1] * 64
        assert tremolo.step == tremolo.increment * 2.0 ** -22
        assert tremolo.keep == 1.0 - tremolo.step

        native = upload(81, {46: code, 48: 127 - code})
        exciter = Exciter()
        library.fmpm_exciter_controls(C.byref(exciter), code, 127 - code)
        assert exciter.drive == native[12, 0x43] / 16384
        assert abs(exciter.mix - native[12, 0x65] / 32768 * (32767 / 32768)**2) < 2.0 ** -24

    ratios = (2, 4, 6)
    for code in range(68):
        ratio = ratios[code % len(ratios)]
        compressor = Compressor()
        library.fmpm_compressor_release_ratio(C.byref(compressor), code, ratio)
        measured = (
            0x7f61, 0x7f96, 0x7fc0, 0x7fd3, 0x7fdd, 0x7fe3, 0x7fe8, 0x7feb,
            0x7fed, 0x7ff0, 0x7ff2, 0x7ff5, 0x7ff7, 0x7ff9, 0x7ffb, 0x7ffe,
        )
        assert compressor.dynamics.release == measured[min(code, 15)] / 32768
        assert compressor.dynamics.ratio == ratios.index(ratio)
    print("Verified 128 Tremolo rates and 128 Exciter drive/mix pairs against H8 uploads.")
    print("Verified Compressor release against the MU2000 detector coefficients.")

    for settings, output_index in ((MEG_DRIVE_SETTINGS, 6), (MEG_AMP_SETTINGS, 5)):
        for values, expected in settings.items():
            actual = (C.c_uint16 * 2)()
            library.fmpm_meg_drive_parameters(values[2], values[output_index],
                                             C.byref(actual), C.byref(actual, 2))
            assert tuple(actual) == expected
    for drive in range(128):
        # Sweep all level codes for monotonicity and a true mute.
        levels = []
        for output in range(128):
            actual = (C.c_uint16 * 2)()
            library.fmpm_meg_drive_parameters(drive, output, C.byref(actual), C.byref(actual, 2))
            assert actual[0] == 704 + 32063 * drive // 127
            levels.append(actual[1])
        assert levels[0] == 0 and levels[1] >= 1 and levels == sorted(levels)
    print("Verified the known MU2000 gain pairs and the full 128×128 Drive and Output ranges.")


def main():
    options = argparse.ArgumentParser(description=__doc__)
    options.add_argument("research", type=Path)
    args = options.parse_args()
    with TemporaryDirectory() as folder:
        path = Path(folder) / "delay.so"
        subprocess.run(["cc", "-shared", "-fPIC", "-O2", "-ffp-contract=off",
                        ROOT / "firmware/delay_lr.c", ROOT / "firmware/tremolo.c", ROOT / "firmware/aural_exciter.c",
                        ROOT / "firmware/compressor.c", ROOT / "firmware/meg_dynamics.c",
                        ROOT / "firmware/insert.c", "-o", path], check=True)
        lib = C.CDLL(str(path))
        lib.fmpm_delay_lr_parameters.argtypes = [C.POINTER(Configuration), POINTER, Float2, Float2]
        lib.fmpm_delay_stereo_parameters.argtypes = [C.POINTER(StereoConfiguration), POINTER, Float2, Float2]
        lib.fmpm_delay_mix_codes.argtypes = [C.c_uint, POINTER]
        lib.fmpm_delay_lcr_native_filters.argtypes = [C.POINTER(Configuration), WORD_BUFFER, Float2]
        lib.fmpm_delay_lr_native_filters.argtypes = [C.POINTER(Configuration), WORD_BUFFER]
        lib.fmpm_tremolo_rate.argtypes = [C.POINTER(Tremolo), C.c_uint]
        lib.fmpm_exciter_controls.argtypes = [C.POINTER(Exciter), C.c_uint, C.c_uint]
        lib.fmpm_compressor_release_ratio.argtypes = [C.POINTER(Compressor), C.c_uint, C.c_uint]
        compare_parameters(args.research, lib)
        compare_controls(args.research, lib)


if __name__ == "__main__":
    main()

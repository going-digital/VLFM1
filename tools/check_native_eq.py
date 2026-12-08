#!/usr/bin/env python3
"""Check the C mono EQ against native H8 uploads and Yamaha's gain settings."""

import argparse
import cmath
import ctypes
import json
import math
from pathlib import Path
from struct import unpack_from
import tempfile

from check_insert import FLOAT_POINTER, insert_library


FRAMES = 8192
SAMPLE_RATE = 44100


class Eq(ctypes.Structure):
    _fields_ = [
        ("low", ctypes.c_float * 3), ("mid", ctypes.c_float * 5),
        ("high", ctypes.c_float * 3), ("delay", ctypes.c_float * 4),
    ]


class DriveFilter(ctypes.Structure):
    _fields_ = [
        ("low", ctypes.c_float * 3), ("mid", ctypes.c_float * 5),
        ("lowpass", ctypes.c_float * 5), ("delay", ctypes.c_float * 5),
    ]


class AmpFilters(ctypes.Structure):
    _fields_ = [
        ("input", ctypes.c_float * 5), ("cutoff", ctypes.c_float * 5),
        ("cabinet", ctypes.c_float * 5), ("shelf", ctypes.c_float * 3),
        ("state", ctypes.c_float * 7),
    ]


def decoded_filters(words, chorus=False, drive=False):
    def word(slot, scale):
        value = words[slot]
        return (value if value < 32768 else value - 65536) / scale

    def band(numerator, feedback, scale):
        return ([word(slot, scale) for slot in numerator],
                [1.0] + [-word(slot, scale) for slot in feedback])

    if chorus:
        return (band((0x0E, 0x0D), (0x0C,), 16384),
                band((0x15, 0x14, 0x13), (0x12, 0x11), 16384),
                band((0x1E, 0x1D), (0x1C,), 8192))
    low = band((6, 5), (3,), 16384)
    mid = band((12, 11, 10), (9, 8), 16384)
    last = band((16, 17, 18), (15, 14), 2048) if drive else band((18, 17), (15,), 2048)
    return low, mid, last


def response(band, point):
    numerator, denominator = band
    return (sum(value * point ** i for i, value in enumerate(numerator)) /
            sum(value * point ** i for i, value in enumerate(denominator)))


def check_patch(init, process, patch, rom=None):
    words = patch["coefficient_words"]
    low, mid, high = decoded_filters(words, chorus=rom is not None)
    if rom is None:
        params = patch["parameters"]
        mid_frequency = 100 * 10 ** ((params[1] - 14) / 20)
        low_gain, mid_gain, high_gain = params[0], params[2], params[4]
    else:
        params = patch["effect_settings"]
        tangent, = unpack_from(">f", rom, 0xC5D98 + 4 * params[15])
        mid_frequency = math.atan(tangent) * SAMPLE_RATE / math.pi
        low_gain, mid_gain, high_gain = params[8], params[16], params[10]
    mid_point = cmath.exp(-math.tau * 1j * mid_frequency / SAMPLE_RATE)
    gains = [(low, 1, low_gain), (mid, mid_point, mid_gain), (high, -1, high_gain)]
    gain_error = max(abs(20 * math.log10(abs(response(band, point))) - (gain - 64))
                     for band, point, gain in gains)
    if gain_error > 0.06:
        raise ValueError(f"{patch['name']} differs from the documented EQ gain by {gain_error:.4f} dB")

    frequencies = (0, 32, 63, 125, 250, 500, mid_frequency, 2000, 4000, 8000, 16000, SAMPLE_RATE / 2)
    return gain_error, check_impulse(init, process, Eq(), patch, (low, mid, high), frequencies)


def check_impulse(init, process, state, patch, bands, frequencies):
    words = patch["coefficient_words"]
    samples = (ctypes.c_float * FRAMES)(1)
    ctypes.memset(ctypes.byref(state), 0xff, ctypes.sizeof(state))
    init(ctypes.byref(state), (ctypes.c_uint16 * len(words))(*words))
    process(ctypes.byref(state), 503, samples)
    process(ctypes.byref(state), FRAMES - 503, ctypes.cast(ctypes.byref(samples, 503 * 4), FLOAT_POINTER))
    impulse = list(samples)

    # Compare the C impulse with the analytical transfer function separately
    # from the gain checks. Include DC and Nyquist as well as the EQ bands.
    max_error = 0
    for frequency in frequencies:
        point = cmath.exp(-math.tau * 1j * frequency / SAMPLE_RATE)
        reference = math.prod(response(band, point) for band in bands)
        measured = sum(sample * point ** i for i, sample in enumerate(impulse))
        max_error = max(max_error, abs(measured - reference))
    if not all(math.isfinite(value) for value in impulse) or max_error > 0.00005:
        raise ValueError(f"{patch['name']} C impulse differs from the transfer function by {max_error:.6g}")
    return max_error


def check_drive_filters(library, capture):
    patches = [row for row in capture["inserts"] if row["type"] in ("Distortion", "Overdrive")]
    patches.extend(capture.get("variation_drive", ()))
    init = library.fmpm_insert_drive_filter_init
    init.argtypes = [ctypes.POINTER(DriveFilter), ctypes.POINTER(ctypes.c_uint16)]
    init.restype = None
    process = library.fmpm_insert_drive_filter_process
    process.argtypes = [ctypes.POINTER(DriveFilter), ctypes.c_uint, FLOAT_POINTER]
    process.restype = None
    frequencies = (0, 32, 63, 125, 250, 500, 1000, 2000, 4000, 8000, 16000, SAMPLE_RATE / 2)
    error = max(check_impulse(init, process, DriveFilter(), patch,
                              decoded_filters(patch["coefficient_words"], drive=True), frequencies)
                for patch in patches)
    print(f"{len(patches)} native drive filter cascades passed. Maximum transfer-function error {error:.6g}.")


def check_amp_filters(library, patches):
    init = library.fmpm_amp_filters_init
    word_pointer = ctypes.POINTER(ctypes.c_uint16)
    init.argtypes = [ctypes.POINTER(AmpFilters), word_pointer, word_pointer]
    init.restype = None
    process = library.fmpm_amp_filters_process
    process.argtypes = [ctypes.POINTER(AmpFilters), ctypes.c_uint, FLOAT_POINTER]
    process.restype = None

    def band(words, numerator, feedback, shift):
        def decode(slot):
            raw = ctypes.c_int16(words[slot]).value
            return raw / (1 << shift)

        return ([decode(slot) for slot in numerator], [1.0] + [-decode(slot) for slot in feedback])

    maximum = 0.0
    for patch in patches:
        words, input_words = patch["coefficient_words"], patch["input_words"]
        bands = (band(input_words, (4, 3, 2), (1, 0), 14),
                 band(words, (10, 11, 12), (9, 8), 14),
                 band(words, (18, 17, 16), (15, 14), 11),
                 band(words, (6, 5), (3,), 14))
        raw_input = (ctypes.c_uint16 * 5)(*input_words)

        def setup(state, coefficients):
            init(state, raw_input, coefficients)

        frequencies = (0, 32, 125, 500, 1000, 2000, 4000, 8000, 16000, SAMPLE_RATE / 2)
        maximum = max(maximum, check_impulse(setup, process, AmpFilters(), patch, bands, frequencies))
    print(f"{len(patches)} native Amp Simulator filter cascades passed. Maximum transfer-function error {maximum:.6g}.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("native_bank", type=Path, help="Output of capture_factory_inserts.py")
    parser.add_argument("--chorus-bank", type=Path, help="Also check the EQ in native modulation captures")
    parser.add_argument("--rom", type=Path, help="The VL70-m ROM contains the chorus frequency table")
    args = parser.parse_args()
    if args.chorus_bank and not args.rom:
        parser.error("--chorus-bank requires --rom")
    capture = json.loads(args.native_bank.read_text())
    patches = [patch for patch in capture["inserts"]
               if patch["type"] == "3-band EQ"]
    if len(patches) != 11:
        parser.error(f"Expected 11 factory 3-band EQ assignments, found {len(patches)}")
    patches.extend(capture.get("variation_eq", ()))
    with tempfile.TemporaryDirectory(prefix="fmpm-native-eq-") as folder:
        library = insert_library(Path(folder))
        init = library.fmpm_insert_eq_init
        init.argtypes = [ctypes.POINTER(Eq), ctypes.POINTER(ctypes.c_uint16)]
        init.restype = None
        process = library.fmpm_insert_eq_process
        process.argtypes = [ctypes.POINTER(Eq), ctypes.c_uint, FLOAT_POINTER]
        process.restype = None
        results = [check_patch(init, process, patch) for patch in patches]
        check_drive_filters(library, capture)
        if capture.get("variation_amp") and "input_words" in capture["variation_amp"][0]:
            check_amp_filters(library, capture["variation_amp"])
        if args.chorus_bank:
            records = [patch for patch in json.loads(args.chorus_bank.read_text())["modulation"]
                       if patch["native_algorithm"] != 14]
            rom = args.rom.read_bytes()
            chorus_init = library.fmpm_chorus_eq_init
            chorus_init.argtypes = init.argtypes
            chorus_init.restype = None
            chorus_results = [check_patch(chorus_init, process, patch, rom) for patch in records]
            gain, impulse = map(max, zip(*chorus_results))
            print(f"{len(records)} native modulation EQs passed. Maximum gain error {gain:.4f} dB, "
                  f"maximum absolute transfer-function error {impulse:.6g}.")
    gain, impulse = map(max, zip(*results))
    print(f"{len(patches)} factory EQs passed. Maximum gain error {gain:.4f} dB, "
          f"maximum absolute transfer-function error {impulse:.6g}.")


if __name__ == "__main__":
    main()

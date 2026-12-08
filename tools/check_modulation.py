#!/usr/bin/env python3
"""Compare the compact C modulation kernel with the archived SSE kernel probe."""

import argparse
import ctypes
import json
import math
import os
from pathlib import Path
import random
from struct import pack, unpack_from
import subprocess
import tempfile

from check_reverb_layout import bank_records
from capture_factory_delay import attenuation_gain


PROJECT = Path(__file__).resolve().parent.parent
FRAMES = 132_096
Float2 = ctypes.c_float * 2
Float3 = ctypes.c_float * 3
Word2 = ctypes.c_uint16 * 2
FloatPointer = ctypes.POINTER(ctypes.c_float)


class Configuration(ctypes.Structure):
    _fields_ = [
        ("read_offset", Word2), ("write_offset", Word2), ("depth", Word2),
        ("phase_increment", ctypes.c_uint32), ("right_phase", ctypes.c_uint32),
        ("input_filter", (Float3 * 2) * 2), ("feedback", Float2), ("wet", Float2),
        ("input_right", ctypes.c_float),
    ]


class SymphonicTap(ctypes.Structure):
    _fields_ = [("offset", ctypes.c_uint32), ("slow_phase", ctypes.c_uint32), ("fast_phase", ctypes.c_uint32),
                *((name, ctypes.c_float) for name in
                  ("bias", "rate", "feedback", "center", "slow_depth", "fast_depth"))]


class SymphonicConfiguration(ctypes.Structure):
    _fields_ = [("taps", SymphonicTap * 3), ("writes", ctypes.c_uint32 * 2), ("increment", ctypes.c_uint32 * 2),
                ("filter", (Float3 * 2) * 2), ("cross_input", ctypes.c_float), ("right_input", ctypes.c_float),
                ("dry", Float2), ("wet", Float2 * 2)]


def decode_symphonic(data):
    def word(offset):
        return unpack_from("<I", data, 3072 + offset)[0]

    def gain(slot):
        return unpack_from("<f", data, 16 * slot)[0]

    config = SymphonicConfiguration()
    config.writes[:] = word(0x14C), word(0x150)
    config.increment[:] = word(0x2A0), word(0x2A4)
    for i, (offset, base, depth) in enumerate(((0x104, 0x6F, 0x75), (0x118, 0x7A, 0x85), (0x130, 0x89, 0x95))):
        group = base + (2 if i == 0 else 1)
        config.taps[i] = SymphonicTap(word(offset), word(0x2A8 + i * 8), word(0x2AC + i * 8),
                                       gain(base), gain(group + 1), gain(group), gain(group + 2),
                                       gain(depth), gain(depth + 1))
    for channel, bases in enumerate(((0x7E, 0xA7), (0x98, 0x9B))):
        for section, start in enumerate(bases):
            config.filter[channel][section][:] = [gain(start + i) for i in range(3)]
    config.cross_input, config.right_input = gain(0xAA), gain(0xAD)
    config.dry[:] = gain(0xB2), gain(0xB8)
    config.wet[0][:], config.wet[1][:] = (gain(0xB4), gain(0xB5)), (gain(0xB9), gain(0xBA))
    return config


def symphonic_kernel(directory, single_precision):
    wrapper = directory / "symphonic-size.c"
    wrapper.write_text('#include "symphonic.h"\nunsigned state_size(void) { return sizeof(struct fmpm_symphonic); }\n')
    out = directory / ("symphonic-float.so" if single_precision else "symphonic.so")
    flags = ["-DFMPM_SYMPHONIC_FLOAT"] if single_precision else []
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off", "-shared", "-fPIC",
                    *flags, "-I", PROJECT / "firmware", wrapper, PROJECT / "firmware" / "symphonic.c", "-o", out],
                   check=True)
    library = ctypes.CDLL(str(out))
    library.state_size.restype = ctypes.c_uint
    library.fmpm_symphonic_reset.argtypes = [ctypes.c_void_p, ctypes.POINTER(SymphonicConfiguration),
                                           FloatPointer, ctypes.c_uint]
    library.fmpm_symphonic_reset.restype = ctypes.c_int
    library.fmpm_symphonic_process.argtypes = [ctypes.c_void_p, ctypes.c_uint, FloatPointer]
    library.fmpm_symphonic_process.restype = ctypes.c_int
    return library


def render_symphonic(library, config, stimulus, capacity, block):
    state = ctypes.create_string_buffer(library.state_size())
    ram = (ctypes.c_float * capacity)(*([float("nan")] * capacity))
    if library.fmpm_symphonic_reset(state, ctypes.byref(config), ram, capacity) != 0:
        raise ValueError("Symphonic reset rejected a power-of-two history")
    audio = (ctypes.c_float * (2 * FRAMES)).from_buffer_copy(stimulus)
    for start in range(0, FRAMES, block):
        pointer = ctypes.cast(ctypes.byref(audio, start * 8), FloatPointer)
        if library.fmpm_symphonic_process(state, min(block, FRAMES - start), pointer) != 0:
            return None
    return audio, bytes(ram)


def compare_symphonic_controls(config, settings, records):
    matches = [row for row in records if row["type"] == "Symphonic" and
               list(settings[2:5]) == row["effect_settings"][2:5]]
    if not matches:
        raise ValueError("Symphonic reference has no factory match for rate, depth and offset")
    for row in matches:
        expected = row["clock_word"] * 64, row["clock_word"] * 512
        depths = [(row["depth_words"][2 * i + 1] * 4, row["depth_words"][2 * i] * 2) for i in range(3)]
        if tuple(config.increment) != expected or [(tap.slow_depth, tap.fast_depth) for tap in config.taps] != depths:
            raise ValueError(f"Symphonic oscillator units differ for {row['name']}")
        native = [row["delay_words"][i] for i in (9, 15, 21)]
        software = sorted(tap.offset for tap in config.taps)
        print(f"{row['name']}: matched the oscillator units. Native tap words {native}, software offsets {software}.")


def check_symphonic(directory, oracle, records, stimulus, native_bank):
    exact = symphonic_kernel(directory, False)
    hardware_float = symphonic_kernel(directory, True)
    native = json.loads(native_bank.read_text())["symphonic_phaser"] if native_bank else []
    count = 0
    for i, row in enumerate(records):
        if row[20] != 68:
            continue
        count += 1
        source, config_path, output = (directory / name for name in ("symphonic-in.bin", "symphonic-config.bin",
                                                                      "symphonic-reference.bin"))
        data = row[104 + 3840:104 + 7680]
        config = decode_symphonic(data)
        source.write_bytes(stimulus)
        config_path.write_bytes(data)
        subprocess.run([oracle, "3", config_path, source, output], check=True)
        reference = output.read_bytes()
        reference_audio = reference[:len(stimulus)]
        reference_ram = reference[len(stimulus) + 36:]
        if len(reference_ram) != 131072 * 4:
            raise ValueError("Unexpected Symphonic oracle history size")

        for power in range(1, 18):
            capacity = 1 << power
            rendered = render_symphonic(exact, config, stimulus, capacity, 127)
            if rendered is not None:
                break
        else:
            raise ValueError("Could not render Symphonic even with the full reference history")
        audio, actual_ram = rendered
        if bytes(audio) != reference_audio:
            raise ValueError(f"Symphonic case {i} audio differs from the software reference")
        mask = capacity - 1
        for address in range(capacity):
            offset = (address + FRAMES) & mask
            age, writer = min((((offset - write - 1) & mask) + 1, -slot)
                              for slot, write in enumerate(config.writes))
            original_address = (-FRAMES + age + config.writes[-writer]) & 131071
            if actual_ram[4 * address:4 * address + 4] != reference_ram[4 * original_address:4 * original_address + 4]:
                raise ValueError(f"Symphonic case {i} history differs at compact address {address}")

        trial = render_symphonic(hardware_float, config, stimulus, capacity, 61)
        if trial is None:
            raise ValueError(f"Symphonic float case {i} requires more delay memory")
        samples, _ = trial
        errors = [abs(a - b) for a, b in zip(audio, samples)]
        if not all(map(math.isfinite, errors)):
            raise ValueError(f"Symphonic float case {i} produced a nonfinite sample")
        rms = math.sqrt(math.fsum(error * error for error in errors) / len(errors))
        print(f"Demo {i}: exact C audio and {capacity}-sample history match over {FRAMES:,} frames. "
              f"Single precision max error {max(errors):.6g} and RMS {rms:.6g}.")
        if native_bank:
            compare_symphonic_controls(config, row[20:41], native)
    if not count:
        raise ValueError("No Symphonic cases in the archive")

def kernel(directory):
    wrapper = directory / "size.c"
    wrapper.write_text('#include "chorus.h"\nunsigned modulation_size(void) { return sizeof(struct fmpm_chorus); }\n')
    out = directory / "modulation.so"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off", "-fPIC", "-shared",
                    "-I", PROJECT / "firmware", wrapper, PROJECT / "firmware" / "chorus.c", "-o", out], check=True)
    library = ctypes.CDLL(str(out))
    library.modulation_size.restype = ctypes.c_uint
    library.fmpm_chorus_reset.argtypes = [ctypes.c_void_p, ctypes.POINTER(Configuration), FloatPointer, ctypes.c_uint]
    library.fmpm_chorus_reset.restype = ctypes.c_int
    library.fmpm_chorus_process.argtypes = [ctypes.c_void_p, ctypes.c_uint, FloatPointer]
    library.fmpm_chorus_process.restype = None
    return library


def decode(data):
    def word(offset):
        return unpack_from("<I", data, 3072 + offset)[0]

    def coefficient(slot, lane=0):
        return unpack_from("<f", data, 16 * slot + 4 * lane)[0]

    config = Configuration()
    config.read_offset[:] = (word(0x88), word(0x9C))
    config.write_offset[:] = (word(0xD0), word(0xBC))
    config.depth[:] = (word(0x234), word(0x238))
    config.phase_increment = word(0x228)
    config.right_phase = word(0x22C)
    config.input_right = coefficient(0x50)
    config.feedback[:] = coefficient(0x4F), coefficient(0x42)
    config.wet[:] = coefficient(0x60), coefficient(0x69)
    for channel in range(2):
        for section, start in enumerate((0x49, 0x4C)):
            config.input_filter[channel][section][:] = [coefficient(start + i, 2 * channel) for i in range(3)]
    return config


def histories(config):
    writes = [word & ~3 for word in config.write_offset]
    lengths = [max(4, read - write) + depth + 1
               for read, write, depth in zip(config.read_offset, config.write_offset, config.depth)]
    if writes[0] == writes[1]:
        return [(writes[0], max(lengths))]
    return list(zip(writes, lengths))


def check_case(library, oracle, directory, index, data, stimulus):
    config = decode(data)
    lines = histories(config)
    capacity = sum(length for _, length in lines)
    source, configuration, output = (directory / name for name in ("input.bin", "config.bin", "output.bin"))
    source.write_bytes(stimulus)
    configuration.write_bytes(data)
    subprocess.run([oracle, "5", configuration, source, output], check=True)
    reference = output.read_bytes()

    state = ctypes.create_string_buffer(library.modulation_size())
    ram = (ctypes.c_float * capacity)(*([float("nan")] * capacity))
    if library.fmpm_chorus_reset(state, ctypes.byref(config), ram, capacity - 1) == 0:
        raise ValueError("Modulation accepted an undersized history")
    if library.fmpm_chorus_reset(state, ctypes.byref(config), ram, capacity):
        raise ValueError(f"Modulation rejected archived case {index}")
    audio = (ctypes.c_float * (2 * FRAMES)).from_buffer_copy(stimulus)
    for start in range(0, FRAMES, 127):
        pointer = ctypes.cast(ctypes.byref(audio, start * 8), FloatPointer)
        library.fmpm_chorus_process(state, min(127, FRAMES - start), pointer)
    rendered = bytes(audio)
    if rendered != reference[:len(rendered)]:
        first = next(i for i in range(2 * FRAMES) if rendered[4 * i:4 * i + 4] != reference[4 * i:4 * i + 4])
        raise ValueError(f"Modulation case {index} diverged at frame {first // 2}, channel {first % 2}")

    base = 0
    candidate = bytes(ram)
    for write, length in lines:
        for frame in range(FRAMES - length, FRAMES):
            offset = 4 * (base + frame % length)
            address = (frame - write) & 32767
            expected = len(rendered) + 36 + 4 * address
            if candidate[offset:offset + 4] != reference[expected:expected + 4]:
                raise ValueError(f"Modulation case {index} delay history differs at frame {frame}")
        base += length
    print(f"Demo {index}: byte-identical audio and {capacity:,}-sample history.", flush=True)


def compare_native_controls(path, configurations):
    records = json.loads(path.read_text())["modulation"]
    matches = {bytes(row["effect_settings"]): row for row in records}
    errors = []
    checked = set()
    flanger_matches = 0
    for configuration in configurations:
        settings = configuration[20:41]
        native = matches.get(settings)
        if native is None or settings in checked:
            continue
        checked.add(settings)
        data = configuration[104:104 + 3840]
        config = decode(data)
        active_depths = {word for word in native["depth_words"] if word}
        if config.phase_increment != native["clock_word"] * 64 or (
                len(active_depths) == 1 and set(config.depth) != {2 * next(iter(active_depths))}):
            raise ValueError(f"LFO units differ for {native['name']}")
        if native["type"] == "Flanger":
            flanger_matches += 1
            compare_flanger_controls(native, config)
        for key, slots, scale in (("return_codes", (0x17, 0x0E), 1.0),
                                  ("to_reverb_codes", (0x12, 0x13), math.sqrt(2))):
            for code, slot in zip(native[key], slots):
                expected, = unpack_from("<f", data, 16 * slot)
                actual = scale * attenuation_gain(code)
                if expected == actual == 0:
                    continue
                if expected <= 0 or actual <= 0:
                    raise ValueError(f"Modulation mute routing differs for {native['name']}")
                errors.append(abs(20 * math.log10(actual / expected)))
    if not checked or not errors or max(errors) > 0.1:
        raise ValueError("Native and archived modulation controls do not agree")
    if not flanger_matches:
        raise ValueError("No archived Flanger controls matched the native bank")
    print(f"Compared {len(checked)} matched H8 and archived setups. Clock and depth units agree. "
          f"Maximum return or reverb-send gain error {max(errors):.3f} dB.")


def compare_flanger_controls(native, config):
    selectors = native["select_words"]
    phase = ((selectors[5] - selectors[1]) & 7) << 20
    if config.right_phase != phase:
        raise ValueError(f"Flanger phase units differ for {native['name']}")
    delays = native["delay_words"]
    for channel, (tap, anchor, depth, feedback) in enumerate(((9, 27, 1, 0x31), (21, 25, 5, 0x35))):
        raw = native["coefficient_words"][feedback]
        signed = (raw ^ 0x8000) - 0x8000
        if config.feedback[channel] != (signed // 64) / 512:
            raise ValueError(f"Flanger feedback quantization differs for {native['name']}")
        software_min = max(4, config.read_offset[channel] - config.write_offset[channel])
        # This is a timing hypothesis. 0x100 is the uploaded left base.
        candidate_min = delays[tap] - delays[anchor] + delays[27] - native["depth_words"][depth]
        print(f"{native['name']}, channel {channel + 1}: minimum software age {software_min}; "
              f"native-base candidate {candidate_min} ({candidate_min - software_min:+d} samples).")


def compare_delay_sends(native_bank, delay_bank):
    modulation = {(row["bank"], row["program"]): row
                  for row in json.loads(native_bank.read_text())["modulation"]}
    matched = active = 0
    for delay in json.loads(delay_bank.read_text())["delay_lr"]:
        native = modulation.get((delay["bank"], delay["program"]))
        if delay["routing"] != "system" or native is None:
            continue
        codes = [code for _, code in native["variation_to_chorus_registers"]]
        if codes != delay["mix_codes"]["to_chorus"]:
            raise ValueError(f"Variation-to-Chorus uploads disagree for {delay['name']}")
        matched += 1
        active += any(code != 255 for code in codes)
    if not matched:
        raise ValueError("No system Delay L/R assignments matched the modulation bank")
    print(f"Compared {matched} system Delay L/R cross-sends. {active} have an active cross-send.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("demo_bank", type=Path, help="Archived demo_configurations.bin")
    parser.add_argument("oracle", type=Path, help="Built effect_kernel_probe from the reverse engineering project")
    parser.add_argument("--native-bank", type=Path, help="Also compare native oscillator units and return codes")
    parser.add_argument("--delay-bank", type=Path, help="Cross-check Variation-to-Chorus writes with Delay L/R")
    parser.add_argument("--symphonic", action="store_true", help="Also verify the Symphonic software kernel")
    parser.add_argument("--symphonic-native-bank", type=Path, help="Compare Symphonic oscillator units with the H8")
    args = parser.parse_args()
    if args.delay_bank and not args.native_bank:
        parser.error("--delay-bank requires --native-bank.")
    if args.symphonic_native_bank and not args.symphonic:
        parser.error("--symphonic-native-bank requires --symphonic.")
    records = bank_records(args.demo_bank, b"MEGDEMO1")
    rng = random.Random(0x5345)
    signal = [float(rng.randrange(-8192, 8192)) for _ in range(100_000)]
    stimulus = pack(f"<{len(signal)}f", *signal) + bytes(8 * FRAMES - 4 * len(signal))
    with tempfile.TemporaryDirectory(prefix="fmpm-modulation-") as folder:
        directory = Path(folder)
        library = kernel(directory)
        for index, row in enumerate(records):
            if row[20] in (65, 66, 67):
                check_case(library, args.oracle.resolve(), directory, index, row[104:104 + 3840], stimulus)
        if args.symphonic:
            tail = pack("<2048f", *(rng.randrange(-8192, 8192) for _ in range(2048)))
            check_symphonic(directory, args.oracle.resolve(), records, stimulus[:-len(tail)] + tail,
                            args.symphonic_native_bank)
    if args.native_bank:
        compare_native_controls(args.native_bank, records)
    if args.delay_bank:
        compare_delay_sends(args.native_bank, args.delay_bank)


if __name__ == "__main__":
    main()

#!/usr/bin/env python3
"""Compare the scalar C delay kernels with the archived Zig reference."""

import argparse
import cmath
import ctypes
import json
import math
import os
from pathlib import Path
import platform
import random
from struct import pack, pack_into, unpack_from
import subprocess
import tempfile

from capture_factory_delay import CROSS_DELAY, DELAY_LCR, DELAY_LR, DELAY_NAMES, ECHO, attenuation_gain
from check_reverb_layout import bank_records


PROJECT = Path(__file__).resolve().parent.parent
FRAMES = 132_096
WORDS_START = 3072
OFFSET_WORDS = (0x104, 0x118, 0x130, 0x144, 0x14C, 0x150)
Float2 = ctypes.c_float * 2
Float3 = ctypes.c_float * 3
Word2 = ctypes.c_uint16 * 2
FloatPointer = ctypes.POINTER(ctypes.c_float)


class Configuration(ctypes.Structure):
    _fields_ = [
        ("feedback_age", Word2), ("output_age", Word2),
        ("input_filter", (Float3 * 2) * 2),
        ("feedback_filter", Float2 * 2), ("input_right", ctypes.c_float),
        ("feedback_gain", Float2), ("direct", Float2 * 2), ("taps", Float3 * 2),
    ]


class StereoConfiguration(ctypes.Structure):
    _fields_ = [
        ("read_offset", ctypes.c_uint32 * 4), ("write_offset", ctypes.c_uint32 * 2),
        ("input_filter", (Float3 * 2) * 2), ("damping", Float2 * 2), ("right_input", Float2),
        ("feedback", Float2 * 2), ("direct", Float2 * 2), ("taps", Float3 * 2),
    ]


def stereo_kernel(directory):
    wrapper = directory / "stereo-size.c"
    wrapper.write_text('#include "delay_stereo.h"\nunsigned stereo_size(void) { return sizeof(struct fmpm_delay_stereo); }\n')
    out = directory / "stereo.so"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off", "-shared", "-fPIC",
                    "-I", PROJECT / "firmware", wrapper, PROJECT / "firmware" / "delay_stereo.c", "-o", out],
                   check=True)
    library = ctypes.CDLL(str(out))
    library.stereo_size.restype = ctypes.c_uint
    library.fmpm_delay_stereo_reset.argtypes = [ctypes.c_void_p, ctypes.POINTER(StereoConfiguration),
                                              FloatPointer, ctypes.c_uint]
    library.fmpm_delay_stereo_reset.restype = ctypes.c_int
    library.fmpm_delay_stereo_process.argtypes = [ctypes.c_void_p, ctypes.c_uint, FloatPointer]
    library.fmpm_delay_stereo_process.restype = None
    return library


def decode_stereo(data):
    def gain(slot):
        return unpack_from("<f", data, 16 * slot)[0]

    config = StereoConfiguration()
    offsets = [unpack_from("<I", data, WORDS_START + offset)[0] for offset in OFFSET_WORDS]
    config.read_offset[:], config.write_offset[:] = offsets[:4], offsets[4:]
    shared = decode_config(data, (0, 0, 0, 0))
    config.input_filter, config.damping = shared.input_filter, shared.feedback_filter
    config.right_input[:] = shared.input_right, gain(0xAD)
    config.feedback[0][:], config.feedback[1][:] = shared.feedback_gain, (gain(0xAE), gain(0xAF))
    config.direct, config.taps = shared.direct, shared.taps
    return config


def check_stereo(directory, probe, research, stimulus):
    library = stereo_kernel(directory)
    records = bank_records(research / "effects" / "demo_configurations.bin", b"MEGDEMO1")
    seen = set()
    for index, record in enumerate(records):
        effect = record[41]
        if effect not in (ECHO, CROSS_DELAY):
            continue
        seen.add(effect)
        data = record[104:104 + 3840]
        config = decode_stereo(data)
        # The archive has four live Echo reads and two live Cross Delay reads.
        lengths = [0, 0]
        writes = [value & ~3 for value in config.write_offset]
        for read in config.read_offset[:4 if effect == ECHO else 2]:
            age, line = min((((read & ~3) - write) % 131072 or 131072, line)
                            for line, write in enumerate(writes))
            lengths[line] = max(lengths[line], age)
        capacity = sum(lengths)
        source, cfg_path, output = (directory / name for name in ("stereo-in.bin", "stereo-config.bin", "stereo-out.bin"))
        source.write_bytes(stimulus)
        cfg_path.write_bytes(data)
        subprocess.run([probe, "4", cfg_path, source, output], check=True)
        reference = output.read_bytes()
        state = ctypes.create_string_buffer(library.stereo_size())
        history = (ctypes.c_float * capacity)(*([math.nan] * capacity))
        reset = library.fmpm_delay_stereo_reset
        if reset(state, ctypes.byref(config), history, capacity - 1) == 0:
            raise ValueError("Stereo delay accepted an undersized history")
        if reset(state, ctypes.byref(config), history, capacity):
            raise ValueError("Stereo delay rejected the archived history lengths")
        audio = (ctypes.c_float * (FRAMES * 2)).from_buffer_copy(stimulus)
        for start in range(0, FRAMES, 127):
            pointer = ctypes.cast(ctypes.byref(audio, start * 8), FloatPointer)
            library.fmpm_delay_stereo_process(state, min(127, FRAMES - start), pointer)
        if bytes(audio) != reference[:len(stimulus)]:
            raise ValueError(f"Stereo delay demo {index} differs from the archived audio")
        packed = bytes(history)
        base = 0
        for write, length in zip(writes, lengths):
            for frame in range(FRAMES - length, FRAMES):
                cell = (write - (frame & ~3) + (frame & 3)) & 131071
                oracle = len(stimulus) + 36 + 4 * cell
                saved = 4 * (base + frame % length)
                if packed[saved:saved + 4] != reference[oracle:oracle + 4]:
                    raise ValueError(f"Stereo delay demo {index} differs in the live delay history at frame {frame}")
            base += length
        print(f"{DELAY_NAMES[effect]} demo {index}: byte-identical audio and "
              f"{capacity:,}-sample history over {FRAMES:,} frames.", flush=True)
    if seen != {ECHO, CROSS_DELAY}:
        raise ValueError("Expected archived cases for Echo and Cross Delay")


def kernel(directory):
    wrapper = directory / "size.c"
    wrapper.write_text('#include "delay_lr.h"\nunsigned delay_size(void) { return sizeof(struct fmpm_delay_lr); }\n')
    out = directory / "delay.so"
    subprocess.run([os.environ.get("CC", "cc"), "-std=c11", "-O2", "-ffp-contract=off", "-fPIC", "-shared",
                    "-I", PROJECT / "firmware", wrapper, PROJECT / "firmware" / "delay_lr.c", "-o", out], check=True)
    library = ctypes.CDLL(str(out))
    library.delay_size.restype = ctypes.c_uint
    library.fmpm_delay_lr_native_filters.argtypes = [ctypes.POINTER(Configuration), ctypes.POINTER(ctypes.c_uint16)]
    library.fmpm_delay_lr_native_filters.restype = None
    library.fmpm_delay_lcr_native_filters.argtypes = [ctypes.POINTER(Configuration),
                                                     ctypes.POINTER(ctypes.c_uint16), FloatPointer]
    library.fmpm_delay_lcr_native_filters.restype = None
    library.fmpm_delay_lr_reset.argtypes = [ctypes.c_void_p, ctypes.POINTER(Configuration),
                                           FloatPointer, ctypes.c_uint]
    library.fmpm_delay_lr_reset.restype = ctypes.c_int
    library.fmpm_delay_lr_reset_split.argtypes = [ctypes.c_void_p, ctypes.POINTER(Configuration),
                                                 FloatPointer, ctypes.c_uint, FloatPointer, ctypes.c_uint]
    library.fmpm_delay_lr_reset_split.restype = ctypes.c_int
    library.fmpm_delay_lr_process.argtypes = [ctypes.c_void_p, ctypes.c_uint, FloatPointer]
    library.fmpm_delay_lr_process.restype = None
    return library


def reference_probe(directory, research, zig, native):
    # Keep the archived probe's binary I/O unchanged and let it select the
    # native read phases. The Zig DSP code is used directly from the checkout.
    source = (research / "effect_kernel_probe.zig").read_text()
    if native:
        original = ".{ .coefficients = config.coefficients };"
        if source.count(original) != 1:
            raise ValueError("Unsupported archived reference probe")
        source = source.replace(original, ".{ .coefficients = config.coefficients, .native_delay = true };")
    work = directory / ("probe_native.zig" if native else "probe_software.zig")
    work.write_text(source)
    command = [zig, "build-exe", work, "-OReleaseSafe", "-lc", "--cache-dir", directory / "cache",
               "--global-cache-dir", directory / "global-cache"]
    if platform.system() == "Darwin":
        sdk = subprocess.check_output(["xcrun", "--show-sdk-path"], text=True).strip()
        arch = "aarch64" if platform.machine() == "arm64" else "x86_64"
        command.extend(["-target", f"{arch}-macos.15.0", "-L", str(Path(sdk) / "usr/lib")])
    subprocess.run(command, cwd=directory, check=True)
    return work.with_suffix("")


def archived_configs(research):
    records = bank_records(research / "effects" / "demo_configurations.bin", b"MEGDEMO1")
    for index, record in enumerate(records):
        if record[41] != DELAY_LR:
            continue
        params = [128 * record[pos] + record[pos + 1] for pos in range(43, 51, 2)]
        ages = [params[i] * 1129 // 256 + bias for i, bias in ((2, 9), (3, 9), (0, 14), (1, 14))]
        yield f"demo {index}", bytearray(record[104:104 + 3840]), ages


def archived_lcr_configs(research):
    records = bank_records(research / "effects" / "demo_configurations.bin", b"MEGDEMO1")
    for index, record in enumerate(records):
        if record[41] != DELAY_LCR:
            continue
        data = record[104:104 + 3840]
        offsets = [unpack_from("<I", data, WORDS_START + word)[0] for word in OFFSET_WORDS]
        values = [128 * record[pos] + record[pos + 1] for pos in range(43, 51, 2)]
        expected = [(values[parameter] * 441 + 99) // 100 for parameter in (3, 1, 0, 2)]
        if offsets[:4] != expected or any(word & ~3 for word in offsets[4:]):
            raise ValueError(f"Unexpected Delay L/C/R software tap positions for demo {index}")
        yield f"Delay L/C/R demo {index}", data, [word & ~3 for word in offsets[:4]]


def decode_config(data, ages):
    def coefficient(slot, lane=0):
        return unpack_from("<f", data, 16 * slot + 4 * lane)[0]

    config = Configuration()
    config.feedback_age[:] = ages[:2]
    config.output_age[:] = ages[2:]
    for channel in range(2):
        lane = 2 * channel
        for section, start in enumerate((0x7E, 0xA7)):
            config.input_filter[channel][section][:] = [coefficient(start + i, lane) for i in range(3)]
        config.feedback_filter[channel][:] = [coefficient(0x9E + 2 * channel + i) for i in range(2)]
    config.input_right = coefficient(0xAA)
    config.feedback_gain[:] = [coefficient(0xAB), coefficient(0xAC)]
    config.direct[0][:] = [coefficient(0xB2), coefficient(0xB3)]
    config.direct[1][:] = [coefficient(0xB7), coefficient(0xB8)]
    config.taps[0][:] = [coefficient(slot) for slot in (0xB4, 0xB5, 0xB6)]
    config.taps[1][:] = [coefficient(slot) for slot in (0xB9, 0xBA, 0xBB)]
    return config


def render(library, data, ages, stimulus):
    config = decode_config(data, ages)
    state = ctypes.create_string_buffer(library.delay_size())
    length = max(ages)
    split = length // 2
    ram = (ctypes.c_float * split)(*([float("nan")] * split))
    tail = (ctypes.c_float * (length - split))(*([float("nan")] * (length - split)))
    reset = library.fmpm_delay_lr_reset
    if reset(state, ctypes.byref(config), ram, split) == 0:
        raise ValueError("C delay accepted an undersized history")
    if library.fmpm_delay_lr_reset_split(state, ctypes.byref(config), ram, split, tail, len(tail)):
        raise ValueError("C delay rejected the verified tap lengths")
    audio = (ctypes.c_float * (FRAMES * 2)).from_buffer_copy(stimulus)
    # Cross callback, phase and history boundaries with non-multiple-of-four chunks.
    for start in range(0, FRAMES, 127):
        pointer = ctypes.cast(ctypes.byref(audio, start * 8), FloatPointer)
        library.fmpm_delay_lr_process(state, min(127, FRAMES - start), pointer)
    return bytes(audio), bytes(ram) + bytes(tail)


def validate(library, probe, directory, case, stimulus, native=True):
    name, data, ages = case
    if native:
        for word, value in zip(OFFSET_WORDS, [*ages, 0, 0]):
            pack_into("<I", data, WORDS_START + word, value)
    source, config, output = (directory / name for name in ("input.bin", "config.bin", "output.bin"))
    source.write_bytes(stimulus)
    config.write_bytes(data)
    subprocess.run([probe, "4", config, source, output], check=True)
    expected = output.read_bytes()
    audio, ram = render(library, data, ages, stimulus)
    if audio != expected[:len(audio)]:
        first = next(i for i in range(FRAMES * 2) if audio[i * 4:i * 4 + 4] != expected[i * 4:i * 4 + 4])
        raise ValueError(f"{name} diverged at frame {first // 2}, channel {first % 2}")
    length = max(ages)
    for frame in range(FRAMES - length, FRAMES):
        candidate_offset = 4 * (frame % length)
        reference_index = (-(frame & ~3) + (frame & 3)) & 131071
        reference_offset = len(audio) + 36 + 4 * reference_index
        if ram[candidate_offset:candidate_offset + 4] != expected[reference_offset:reference_offset + 4]:
            raise ValueError(f"{name} differs in the recent delay history at frame {frame}")
    print(f"{name}: byte-identical audio and {length:,}-sample history", flush=True)


def validate_native_filters(library, bank):
    records = json.loads(bank.read_text())["delay_lr"]
    frames = 8192
    state = ctypes.create_string_buffer(library.delay_size())
    ram = (ctypes.c_float * 31)()
    peak_error = 0
    for record in records:
        words = record["coefficient_words"]

        def coefficient(slot, scale):
            bits = words[slot - 0x38]
            return (bits if bits < 32768 else bits - 65536) / scale

        config = Configuration()
        config.feedback_age[:] = (13, 19)
        config.output_age[:] = (27, 31)
        config.taps[0][1] = config.taps[1][2] = 1
        library.fmpm_delay_lr_native_filters(ctypes.byref(config), (ctypes.c_uint16 * 56)(*words))
        if library.fmpm_delay_lr_reset(state, ctypes.byref(config), ram, len(ram)):
            raise ValueError("C delay rejected the native filter probe")
        impulse = (ctypes.c_float * (frames * 2))(1)
        library.fmpm_delay_lr_process(state, frames, impulse)
        channels = (impulse[0::2], impulse[1::2])
        if not all(math.isfinite(value) for value in impulse):
            raise ValueError(f"{record['name']} produced a nonfinite delay response")
        for frequency in (0, 20, 500, 1000, 5000, 20000, 22050):
            z = cmath.exp(-2j * math.pi * frequency / 44100)
            high = (coefficient(0x52, 8192) + coefficient(0x51, 8192) * z) / (1 - coefficient(0x50, 8192) * z)
            low = (coefficient(0x3D, 16384) + coefficient(0x3C, 16384) * z) / (1 - coefficient(0x3B, 16384) * z)
            feedback = (coefficient(0x6F, 16384) + coefficient(0x57, 16384) * z) * (z ** 13 + z ** 19)
            for signal, age in zip(channels, (27, 31)):
                expected = high * low * z ** age / (1 - feedback)
                measured = sum(sample * z ** i for i, sample in enumerate(signal))
                error = abs(expected - measured)
                if error > 0.00005:
                    raise ValueError(f"{record['name']} native filter error {error:.6g} at {frequency} Hz")
                peak_error = max(peak_error, error)
    print(f"{len(records)} native filter uploads passed the C transfer-function check. "
          f"Maximum absolute error {peak_error:.6g}.")


def validate_mix(bank, research):
    native = json.loads(bank.read_text())["delay_lr"]
    factory = {bytes(record["variation_settings"]): record for record in native}
    errors = []
    checked = set()
    for record in bank_records(research / "effects" / "demo_configurations.bin", b"MEGDEMO1"):
        if record[41] != DELAY_LR or record[41:80] not in factory:
            continue
        patch = factory[record[41:80]]
        codes = patch["mix_codes"]
        if patch["routing"] == "system":
            checked.add("system")
            routes = ((codes["return"], (0x18, 0x0F), 1),
                      (codes["to_reverb"], (0x14, 0x15), math.sqrt(2)))
            reference_send, = unpack_from("<f", record, 104 + 0x04 * 16)
            if abs(abs(reference_send) - math.sqrt(8)) > 0.001:
                raise ValueError("System delay send scaling differs from the archived software bridge")
        else:
            checked.add("insert")
            routes = ((codes["dry"], (0xB2, 0xB8), 1),
                      (codes["wet"], (0xB5, 0xBB), 1))
        for pair, slots, scale in routes:
            for code, slot in zip(pair, slots):
                oracle, = unpack_from("<f", record, 104 + slot * 16)
                gain = scale * attenuation_gain(code)
                if oracle == gain == 0:
                    continue
                if oracle <= 0 or gain <= 0:
                    raise ValueError(f"Delay L/R mix disagrees with archived software on {patch['name']}")
                errors.append(abs(20 * math.log10(gain / oracle)))
    if checked != {"system", "insert"} or max(errors) > 0.4:
        raise ValueError("Factory delay mix does not agree with the archived insert and system setups")
    print(f"Factory insert and system mix gains differ from their archived software counterparts "
          f"by at most {max(errors):.3f} dB.")


def validate_lcr_filters(library, bank):
    records = json.loads(bank.read_text())["delay_lcr"]
    state = ctypes.create_string_buffer(library.delay_size())
    frames = 8192
    ram = (ctypes.c_float * 31)()
    wet = Float2(0.75, 0.5)
    peak_error = 0
    for row in records:
        words = row["coefficient_words"]

        def coefficient(slot, scale):
            bits = words[slot - 0x38]
            return ((bits ^ 0x8000) - 0x8000) / scale

        config = Configuration()
        config.feedback_age[:] = (13, 19)
        config.output_age[:] = (27, 31)
        library.fmpm_delay_lcr_native_filters(ctypes.byref(config), (ctypes.c_uint16 * 56)(*words), wet)
        if library.fmpm_delay_lr_reset(state, ctypes.byref(config), ram, len(ram)):
            raise ValueError("C delay rejected the Delay L/C/R filter probe")
        impulse = (ctypes.c_float * (frames * 2))(1, 0.5)
        library.fmpm_delay_lr_process(state, frames, impulse)
        channels = (impulse[0::2], impulse[1::2])
        for frequency in (0, 20, 500, 1000, 5000, 20000, 22050):
            z = cmath.exp(-2j * math.pi * frequency / 44100)
            high = (coefficient(0x52, 8192) + coefficient(0x51, 8192) * z) / (1 - coefficient(0x50, 8192) * z)
            low = (coefficient(0x3D, 16384) + coefficient(0x3C, 16384) * z) / (1 - coefficient(0x3B, 16384) * z)
            damping = (coefficient(0x4E, 16384) + coefficient(0x4D, 16384) * z)
            feedback = coefficient(0x5D, 32768) * damping * z ** 13
            history = (1 + 0.5 * coefficient(0x38, 16384)) * high * low / (1 - feedback)
            for channel, (outer, center, age) in enumerate(((0x43, 0x45, 27), (0x62, 0x63, 19))):
                taps = coefficient(outer, 32768) * z ** age + coefficient(center, 32768) * z ** 31
                expected = history * wet[channel] * taps
                error = abs(expected - sum(sample * z ** i for i, sample in enumerate(channels[channel])))
                if not math.isfinite(error) or error > 0.00005:
                    raise ValueError(f"{row['name']} Delay L/C/R error {error:.6g} at {frequency} Hz")
                peak_error = max(peak_error, error)
    print(f"{len(records)} Delay L/C/R native uploads passed the C transfer-function check. "
          f"Maximum absolute error {peak_error:.6g}.")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path, help="Local VL70-m reverse engineering checkout")
    parser.add_argument("--zig", default=os.environ.get("ZIG", "zig"), help="Zig compiler for the independent oracle")
    parser.add_argument("--native-bank", type=Path, help="Also verify filters from a native factory delay capture")
    parser.add_argument("--lcr-bank", type=Path, help="Verify the native Delay L/C/R coefficient decoder")
    parser.add_argument("--echo-cross", action="store_true", help="Verify the archived Echo and Cross Delay kernels")
    args = parser.parse_args()
    if args.echo_cross and (args.native_bank or args.lcr_bank):
        parser.error("--echo-cross cannot be combined with the Delay L/R or Delay L/C/R banks")
    research = args.research.resolve() / "analysis" / "standalone" / "vl_zig"
    rng = random.Random(0xD31A)
    noisy_frames = 50_000
    noise = [float(rng.randrange(-32768, 32768)) for _ in range(noisy_frames * 2)]
    stimulus = pack(f"<{len(noise)}f", *noise) + bytes(8 * (FRAMES - noisy_frames))
    impulse = pack("<ff", 1, -0.5) + bytes(8 * (FRAMES - 1))
    with tempfile.TemporaryDirectory(prefix="fmpm-delay-lr-") as folder:
        directory = Path(folder)
        (directory / "effects").symlink_to(research / "effects", target_is_directory=True)
        if args.echo_cross:
            software = reference_probe(directory, research, args.zig, native=False)
            tail = pack("<2048f", *(rng.randrange(-8192, 8192) for _ in range(2048)))
            check_stereo(directory, software, research, stimulus[:-len(tail)] + tail)
            return
        library = kernel(directory)
        probe = reference_probe(directory, research, args.zig, native=True)
        cases = list(archived_configs(research))
        if len(cases) != 3:
            parser.error(f"Expected three archived Delay L/R cases, found {len(cases)}")
        for case in cases:
            validate(library, probe, directory, case, stimulus)
        for phase in range(4):
            validate(library, probe, directory,
                     (f"phase {phase}", cases[0][1].copy(), [16 + phase, 21 + phase, 26 + phase, 31 + phase]), impulse)
        software = reference_probe(directory, research, args.zig, native=False)
        lcr_cases = list(archived_lcr_configs(research))
        if len(lcr_cases) != 2:
            parser.error(f"Expected two archived Delay L/C/R cases, found {len(lcr_cases)}")
        for case in lcr_cases:
            validate(library, software, directory, case, stimulus, native=False)
        if args.native_bank:
            validate_native_filters(library, args.native_bank)
            validate_mix(args.native_bank, research)
        if args.lcr_bank:
            validate_lcr_filters(library, args.lcr_bank)


if __name__ == "__main__":
    main()

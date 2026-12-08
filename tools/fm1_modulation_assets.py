"""Generate FM-1 Chorus/Phaser constants using Yamaha's archived software controller."""

import hashlib
from math import gcd
from struct import unpack, unpack_from
import sys

from capture_factory_modulation import capture_variation_symphonic
from capture_factory_reverb import capture_class
from check_modulation import decode, decode_symphonic, histories
from check_phaser import configuration, ENGINE_HASH
from check_reverb_layout import patch_settings
from fm1_custom_effect_assets import CHORUS_KEY, VARIATION_KEY, write_lookup


CHORUS = {(65, 0): 1, (65, 1): 2, (65, 2): 3, (65, 8): 1,
          (66, 0): 4, (66, 1): 5, (66, 2): 6, (66, 3): 6,
          (67, 0): 7, (67, 1): 8, (67, 2): 7}
CHORUS_SHAPE_KEY = tuple(offset for offset in CHORUS_KEY if offset != 22)
SYMPHONIC_ROW_BASE = 128
SYMPHONIC_HISTORY = 1024


def floats(values):
    return "{" + ", ".join(float(value).hex() + "f" for value in values) + "}"


def integers(values):
    return "{" + ", ".join(map(str, values)) + "}"


def chorus_initializer(config):
    shape = "{" + ", ".join("{" + ", ".join(map(floats, side)) + "}" for side in config.input_filter) + "}"
    return (f"{{.read_offset = {integers(config.read_offset)}, .write_offset = {integers(config.write_offset)}, "
            f".depth = {integers(config.depth)}, .phase_increment = {config.phase_increment}, "
            f".right_phase = {config.right_phase}, .input_filter = {shape}, "
            f".feedback = {floats(config.feedback)}, .wet = {floats(config.wet)}, "
            f".input_right = {float(config.input_right).hex()}f}}")


def phaser_initializer(data):
    *values, increment, phase = unpack(f"<{len(data) // 4 - 2}f2I", data)
    return ("{.filter = {{" + floats(values[0:3]) + ", " + floats(values[3:6]) + "}, {" +
            floats(values[6:9]) + ", " + floats(values[9:12]) + "}}, " +
            f".dry = {floats(values[12:14])}, " +
            ", ".join(f".{name} = {value.hex()}f" for name, value in
                      zip(("input_left", "input_cross", "input_right"), values[14:17])) +
            ", .stage_pickup = {" + floats(values[17:20]) + ", " + floats(values[20:23]) + "}, "
            ".feedback = {" + floats(values[23:25]) + ", " + floats(values[25:27]) + "}, " +
            f".wet_left = {floats(values[27:30])}, .wet_right = {values[30].hex()}f, " +
            f".lfo_bias = {floats(values[31:33])}, .lfo_depth = {floats(values[33:35])}, " +
            f".increment = {increment}, .right_phase = {phase}}}")


def check_symphonic_history(config, capacity):
    phase_cycle = 1 << 23
    slow, fast = config.increment
    period = phase_cycle // gcd(slow, phase_cycle)
    if period * fast % phase_cycle:
        raise ValueError("Symphonic phases do not share the expected period")

    def triangle(phase):
        phase &= phase_cycle - 1
        return (phase ^ (phase_cycle - 1 if phase & (phase_cycle // 2) else 0)) / (phase_cycle // 2)

    for tap in config.taps:
        drive = [(triangle(i * slow - tap.slow_phase) - tap.bias) * tap.rate for i in range(1, period + 1)]
        end = 0.0
        for value in drive:
            end = value + tap.feedback * end
        # The smoother at the start of each cycle moves monotonically from
        # zero to the periodic fixed point. Check both bounding trajectories.
        initial, periodic = 0.0, end / (1 - tap.feedback ** period)
        minimum, maximum = capacity, 0
        for i, value in enumerate(drive, 1):
            initial = value + tap.feedback * initial
            periodic = value + tap.feedback * periodic
            shared = tap.offset - tap.center * tap.slow_depth * 4
            shared += triangle(i * fast - tap.fast_phase) * tap.fast_depth
            minimum = min(minimum, shared + min(initial, periodic) * tap.slow_depth * 4)
            maximum = max(maximum, shared + max(initial, periodic) * tap.slow_depth * 4)
        # Allow for single-precision rounding accumulated through the
        # smoother and both interpolation positions.
        if minimum < max(config.writes) + 6 or maximum > min(config.writes) + capacity - 6:
            raise ValueError(f"Symphonic reads [{minimum}, {maximum}] exceed the compact history")


def write_symphonic_configs(source, configs):
    template = configs[0]
    filters, rows = {}, []
    for config in configs:
        first = config.taps[0]
        clock = config.increment[0] // 32
        slow = int(first.slow_depth) // 4
        fast = int(first.fast_depth) // 2
        filter_values = tuple(tuple(section) for section in config.filter[0])
        if filter_values != tuple(tuple(section) for section in config.filter[1]):
            raise ValueError("Symphonic filters differ by channel")
        row = first.offset, clock, slow, fast, filters.setdefault(filter_values, len(filters))
        if first.offset > 65535 or max(row[1:]) > 255 or not clock:
            raise ValueError("Symphonic configuration exceeds its compact representation")
        # Reconstruct the compressed configuration and verify every word.
        packed = type(config).from_buffer_copy(bytes(template))
        packed.increment[:] = clock * 32, clock * 256
        for tap, offset in zip(packed.taps, (0, 128, 64)):
            tap.offset = first.offset + offset
            tap.rate = clock / 262144
            tap.feedback = 1 - clock / 131072
            tap.slow_depth, tap.fast_depth = slow * 4, fast * 2
        for channel in packed.filter:
            for section, values in zip(channel, filter_values):
                section[:] = values
        if bytes(packed) != bytes(config):
            raise ValueError("Symphonic configuration would lose precision")
        check_symphonic_history(config, SYMPHONIC_HISTORY)
        rows.append(row)
    source.write(f"enum {{ FACTORY_SYMPHONIC_HISTORY = {SYMPHONIC_HISTORY}, "
                 f"SYMPHONIC_ROW_BASE = {SYMPHONIC_ROW_BASE} }};\n")
    source.write("static const struct fmpm_symphonic_config factory_symphonic_template = {\n")
    source.write("    .taps = {\n")
    for tap in template.taps:
        source.write("        {.slow_phase = %d, .fast_phase = %d, .bias = %sf, .center = %sf},\n" %
                     (tap.slow_phase, tap.fast_phase, float(tap.bias).hex(), float(tap.center).hex()))
    source.write("    },\n")
    source.write(f"    .writes = {integers(template.writes)}, .cross_input = {float(template.cross_input).hex()}f, "
                 f".right_input = {float(template.right_input).hex()}f, .dry = {floats(template.dry)},\n")
    source.write("    .wet = {" + ", ".join(map(floats, template.wet)) + "},\n};\n")
    source.write("static const float factory_symphonic_filters[][2][3] = {\n")
    for sections in filters:
        source.write("    {" + ", ".join(map(floats, sections)) + "},\n")
    source.write("};\nstatic const struct fmpm_symphonic_patch factory_symphonic_patches[] = {\n")
    for row in rows:
        source.write(f"    {integers(row)},\n")
    source.write("};\n")


def load_software_engine(research, engine):
    with engine.open("rb") as stream:
        if hashlib.file_digest(stream, "sha256").hexdigest() != ENGINE_HASH:
            raise ValueError("Expected the S-YXG50 engine used by the VL70-m research project")
    sys.path.insert(0, str(research / "analysis" / "scripts"))
    try:
        from syxg_effects_runtime import Effects, pe_image
    except ImportError as error:
        raise ValueError(f"Modulation asset generation needs the research effects oracle and Unicorn: {error}") from error
    finally:
        sys.path.pop(0)

    return Effects, pe_image(engine)


def write_modulation_assets(output, rom, research, engine, demos=None, *, symphonic=False, variation_symphonic=False):
    Effects, image = load_software_engine(research, engine)
    chorus = Effects(image, sse=True)
    phaser = Effects(image, sse=False)
    symphonic_oracle = Effects(image, sse=False) if symphonic else None
    chorus.controller()
    phaser.controller()
    if symphonic_oracle:
        symphonic_oracle.controller()
    chorus_rows, phaser_rows = {}, {}
    patches, variations = {}, []
    custom_chorus, custom_phaser, custom_variation = [], [], []
    chorus_shapes = {}
    symphonic_rows, custom_symphonic = {}, []
    variation_mid = {}
    variation_symphonic_count = 0
    maximum, maximum_variation = 0, 0
    if variation_symphonic:
        analysis = research / "analysis"
        capture = capture_class(analysis)
        ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()

    def attenuation(position):
        return rom[0xC64F0 + position]

    def pan_attenuation(level, pan):
        return tuple(min(255, attenuation(level) + rom[base + pan]) for base in (0xC6570, 0xC65F0))

    def chorus_row(kind, parameters):
        chorus.control_call(0x28F50, kind)
        for i, value in enumerate(parameters):
            chorus.control_call(0x29000, i, value)
        data = bytes(chorus.u.mem_read(chorus.read32(chorus.state + 0x5C), 3072))
        data += bytes(chorus.u.mem_read(chorus.state, 768))
        config = decode(data)
        size = sum(length for _, length in histories(config))
        return chorus_rows.setdefault(chorus_initializer(config), len(chorus_rows) + 1), size, config

    def software_symphonic(parameters):
        symphonic_oracle.control_call(0x28F80, 0, 10)
        for i, value in enumerate(parameters):
            symphonic_oracle.control_call(0x29040, i, 127 if i == 9 else value)
        data = bytes(symphonic_oracle.u.mem_read(symphonic_oracle.read32(symphonic_oracle.state + 0x5C), 3072))
        data += bytes(symphonic_oracle.u.mem_read(symphonic_oracle.state, 768))
        return decode_symphonic(data)

    def symphonic_row(config):
        return symphonic_rows.setdefault(bytes(config), (SYMPHONIC_ROW_BASE + len(symphonic_rows), config))[0]

    settings = list(patch_settings(rom))
    if demos:
        settings.extend(demos.settings)
    for index, (part, effect) in enumerate(settings):
        kind = tuple(effect[20:22])
        chorus_kind = CHORUS.get(kind)
        parameters = effect[22:32] + effect[35:41]
        if chorus_kind is not None:
            row, size, config = chorus_row(chorus_kind, parameters)
            maximum = max(maximum, size)
            type_and_row = (row, 0)
            if config.phase_increment != effect[22] * 32:
                raise ValueError("Software Chorus rate does not match its saved XG parameter")
            config.phase_increment = 0
            shape_key = bytes(effect[offset] for offset in CHORUS_SHAPE_KEY)
            shape = bytes(config)
            if chorus_shapes.setdefault(shape_key, shape) != shape:
                raise ValueError("Chorus rate changes more than the oscillator increment")
            custom_chorus.append((effect, row))
        elif kind == (68, 0) and symphonic_oracle:
            row = symphonic_row(software_symphonic(parameters))
            type_and_row = (row, 0)
            custom_symphonic.append((effect, row))
        elif kind == (72, 0):
            # The two software topologies accept different stage ranges.
            # Select the topology that retains this factory stage setting.
            stage = parameters[10]
            phaser.control_call(0x28F80, 1, 2 if stage == 4 else 1)
            for i, value in enumerate(parameters):
                phaser.control_call(0x29040, i, 127 if i == 9 else value)
            actual, = unpack_from("<H", phaser.u.mem_read(phaser.control + 0x256 + 20, 2))
            if actual != stage:
                raise ValueError(f"Software Phaser changed factory voice {index}'s stage from {stage} to {actual}")
            row = phaser_rows.setdefault(phaser_initializer(configuration(phaser)), len(phaser_rows) + 1)
            type_and_row = (0, row)
            custom_phaser.append((effect, row))
        else:
            type_and_row = (0, 0)

        variation_kind = CHORUS.get(tuple(effect[41:43]))
        variation = 0
        system = effect[67] == 1
        if variation_kind and (system or effect[67:69] == b"\0\0"):
            parameters = [128 * hi + lo for hi, lo in zip(effect[43:63:2], effect[44:63:2])]
            balance = parameters[9]
            parameters[9] = 127
            row, size, _ = chorus_row(variation_kind, parameters + list(effect[74:80]))
            maximum_variation = max(maximum_variation, size)
            gain = (255, 0) if system else (
                rom[0xC6670 + balance], min(255, 16 + rom[0xC6670 + 128 - balance]))
            reverb, cross = (min(255, attenuation(effect[i]) + 16) for i in (65, 66))
            variations.append((row, int(system), gain, pan_attenuation(effect[63], effect[64]), reverb, cross, 0))
            variation = len(variations)
            custom_variation.append((effect, variation))
        elif variation_symphonic and index < 256 and effect[41:43] == bytes((68, 0)):
            gain, returns, reverb, cross, clock, depth, mid = capture_variation_symphonic(
                capture, rom, ram, part, effect, index)
            parameters = [128 * hi + lo for hi, lo in zip(effect[43:63:2], effect[44:63:2])]
            config = software_symphonic(parameters + list(effect[74:80]))
            expected_depth = [(depth[2 * i + 1] * 4, depth[2 * i] * 2) for i in range(3)]
            if (abs(config.increment[0] - clock * 64) > 32 or config.increment[1] != config.increment[0] * 8 or
                    any(config.dry) or
                    any(tap.slow_depth != slow or abs(tap.fast_depth - fast) > 2
                        for tap, (slow, fast) in zip(config.taps, expected_depth))):
                raise ValueError(f"Software and H8 Symphonic oscillator settings differ at factory index {index}")
            # Keep the H8 clock and depth where the software rounds them
            # down. The smoothing coefficients track the adjusted clock.
            config.increment[:] = clock * 64, clock * 512
            for tap, (_, fast) in zip(config.taps, expected_depth):
                tap.rate = clock / 131072
                tap.feedback = 1 - clock / 65536
                tap.fast_depth = fast
            mid_row = 0
            if effect[75] != 64:
                mid_row = variation_mid.setdefault(mid, len(variation_mid) + 1)
            variations.append((symphonic_row(config), 0, gain, returns, reverb, cross, mid_row))
            variation_symphonic_count += 1
            maximum_variation = max(maximum_variation, SYMPHONIC_HISTORY)
            variation = len(variations)
            custom_variation.append((effect, variation))
        if index < 256 and (any(type_and_row) or variation):
            returns = pan_attenuation(effect[32], effect[33])
            patches[index] = (*type_and_row, returns, min(255, attenuation(effect[34]) + 16), variation)

    if variation_symphonic and (variation_symphonic_count != 4 or not variation_mid):
        raise ValueError("Expected four factory Variation Symphonic inserts and their active mid EQ settings")
    if (not chorus_rows or not phaser_rows or len(chorus_rows) >= SYMPHONIC_ROW_BASE or len(phaser_rows) > 255 or
            (symphonic and not 1 <= len(symphonic_rows) <= 256 - SYMPHONIC_ROW_BASE)):
        raise ValueError(f"Unsupported modulation layout: {len(chorus_rows)} Chorus rows, "
                         f"{len(phaser_rows)} Phaser rows")
    with output.open("w", encoding="ascii") as source:
        source.write(f"enum {{ FACTORY_CHORUS_HISTORY = {maximum}, "
                     f"FACTORY_VARIATION_HISTORY = {maximum_variation} }};\n")
        source.write("static const struct fmpm_chorus_config factory_chorus_configs[] = {\n")
        for row in chorus_rows:
            source.write("    " + row + ",\n")
        source.write("};\nstatic const struct fmpm_phaser_config factory_phaser_configs[] = {\n")
        for row in phaser_rows:
            source.write("    " + row + ",\n")
        source.write("};\nstatic const struct fmpm_modulation_variation factory_modulation_variations[] = {\n")
        for row, system, gain, returns, reverb, cross, mid in variations:
            mid_field = f", {mid}" if variation_symphonic else ""
            source.write(f"    {{{row}, {system}, {integers(gain)}, {integers(returns)}, "
                         f"{reverb}, {cross}{mid_field}}},\n")
        source.write("};\nstatic const struct fmpm_modulation_patch factory_modulation_patches[256] = {\n")
        for index, (chorus_index, phaser_index, returns, reverb, variation) in patches.items():
            source.write(f"    [{index}] = {{{chorus_index}, {phaser_index}, "
                         f"{integers(returns)}, {reverb}, {variation}}},\n")
        source.write("};\n")
        if symphonic:
            write_symphonic_configs(source, [config for _, config in symphonic_rows.values()])
        if variation_symphonic:
            source.write("static const float factory_variation_mid[][5] = {\n")
            for mid in variation_mid:
                source.write(f"    {floats(value / 16384 for value in mid)},\n")
            source.write("};\n")
        if demos:
            write_lookup(source, "custom_chorus_lookup", CHORUS_SHAPE_KEY, custom_chorus)
            if symphonic:
                write_lookup(source, "custom_symphonic_lookup", CHORUS_KEY, custom_symphonic)
            write_lookup(source, "custom_phaser_lookup", CHORUS_KEY, custom_phaser)
            write_lookup(source, "custom_modulation_variation_lookup", VARIATION_KEY, custom_variation)
    print(f"Staged {len(patches)} Chorus-block voices with {len(chorus_rows)} Chorus and "
          f"{len(phaser_rows)} Phaser configurations, {len(symphonic_rows)} Symphonic configurations "
          f"and {len(variations)} Variation assignments. "
          f"History sizes: {maximum} Chorus and {maximum_variation} Variation samples.", flush=True)
    if variation_symphonic:
        print(f"Verified H8 slot, mixer and mid EQ uploads for all {variation_symphonic_count} "
              "Variation Symphonic inserts.", flush=True)

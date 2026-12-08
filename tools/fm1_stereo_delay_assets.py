"""Stage Echo and Cross Delay using the archived Yamaha coefficients."""

import json

from capture_factory_delay import (CROSS_DELAY, DELAY_NAMES, ECHO, check_stereo_delay, factory_route,
                                   mix_codes, words as delay_words)
from capture_factory_inserts import capture_variation_send_pad
from check_delay_lr import decode_stereo
from check_reverb_layout import packed_history_samples
from fm1_modulation_assets import floats, integers, load_software_engine
from pack_factory import PATCH_COUNT

SOFTWARE_TYPE = {ECHO: 16, CROSS_DELAY: 17}
NATIVE_TYPE = {ECHO: 41, CROSS_DELAY: 14}


def history_samples(config):
    lengths = [0, 0]
    primary = [any(config.feedback[side][tap] for side in range(2)) or config.taps[tap][0]
               for tap in range(2)]
    enabled = primary + [any(side[tap] for side in config.taps) for tap in (1, 2)]
    for read, active in zip(config.read_offset, enabled):
        if active:
            age, line = min((((read & ~3) - (write & ~3)) % 131072 or 131072, index)
                            for index, write in enumerate(config.write_offset))
            lengths[line] = max(lengths[line], age)
    return sum(lengths)


def configure(oracle, effects):
    oracle.control_call(0x28F80, 0, SOFTWARE_TYPE[effects[41]])
    parameters = [128 * hi + lo for hi, lo in zip(effects[43:63:2], effects[44:63:2])]
    parameters.extend(effects[74:80])
    for parameter, value in enumerate(parameters):
        oracle.control_call(0x29040, parameter, 127 if parameter == 9 else value)
    data = bytes(oracle.u.mem_read(oracle.read32(oracle.state + 0x5C), 3072))
    data += bytes(oracle.u.mem_read(oracle.state, 768))
    return decode_stereo(data)


def compact_config(config, echo):
    def exact_q9(value):
        scaled = int(value * 512)
        if not -32768 <= scaled <= 32767 or scaled / 512 != value:
            raise ValueError("Stereo delay coefficient cannot be represented exactly")
        return scaled

    def rows(array):
        return tuple(tuple(row) for row in array)

    offsets = tuple(config.read_offset)
    filters = rows(config.input_filter[0])
    damping = config.damping[0][0]
    feedback = tuple(config.feedback[side][side ^ (not echo)] for side in range(2))
    secondary = config.taps[0][1] if echo else 0.0
    primary = 1.0 if echo else 0.5
    matrix = ((feedback[0], 0), (0, feedback[1])) if echo else ((0, feedback[0]), (feedback[1], 0))
    if (any(offset > 65535 for offset in offsets) or
            tuple(config.write_offset) != ((1, 16384) if echo else (16384, 1)) or
            tuple(config.right_input) != ((0, 1) if echo else (1, 0)) or
            rows(config.input_filter[1]) != filters or rows(config.damping) != ((damping, 1 - damping),) * 2 or
            rows(config.feedback) != matrix or rows(config.direct) != ((0, 0), (0, 0)) or
            rows(config.taps) != ((primary, secondary, 0), (primary, 0, secondary))):
        raise ValueError("Unsupported compact stereo delay topology")
    return filters, (offsets, tuple(map(exact_q9, feedback)), exact_q9(damping), exact_q9(secondary), echo)


def load_stereo_delay(banks, settings, reverb_lengths, rom, research, engine, demos):
    records, configurations = {}, {}
    Effects, image = load_software_engine(research, engine)
    oracle = Effects(image, sse=True)
    oracle.controller()
    capacity, post_insert_pad, common_filter = 0, None, None

    def add(index, effects, row, reverb_length):
        nonlocal capacity, common_filter
        config = configure(oracle, effects)
        filters, packed = compact_config(config, effects[41] == ECHO)
        if common_filter is not None and common_filter != filters:
            raise ValueError("Stereo delay input filters differ between captured profiles")
        common_filter = filters
        row_index = configurations.setdefault(packed, len(configurations) + 1)
        records[index] = {**row, "stereo": row_index}
        capacity = max(capacity, reverb_length + history_samples(config))

    for kind, bank in banks.items():
        label = DELAY_NAMES[kind]
        capture = json.loads(bank.read_text())
        if (capture.get("first_coefficient_slot"), capture.get("first_delay_slot")) != ("0x38", "0x1c"):
            raise ValueError(f"Unexpected native {label} bank layout")
        expected = {index for index, (_, effects) in enumerate(settings) if factory_route(effects, kind)}
        matched = set()
        for row in capture["echo_cross"]:
            if row["algorithm"] != label:
                continue
            index = (row["bank"] - 1) * 128 + row["program"] - 1
            if not 1 <= row["program"] <= 128 or index not in expected or index in matched:
                raise ValueError(f"Unexpected or duplicate {label} capture for {row['name']}")
            part, effects = settings[index]
            if (row["variation_settings"] != list(effects[41:80]) or
                    row["routing"] != factory_route(effects, kind) or row["variation_send"] != part[20]):
                raise ValueError(f"{label} capture disagrees with the ROM for {row['name']}")
            coefficients, offsets = row["coefficient_words"], row["delay_words"]
            if (len(coefficients) != 56 or len(offsets) != 28 or
                    any(type(word) is not int or not 0 <= word <= 65535 for word in (*coefficients, *offsets)) or
                    row["tap_words"] != check_stereo_delay(effects, coefficients, offsets, NATIVE_TYPE[kind])):
                raise ValueError(f"Invalid {label} register words for {row['name']}")
            add(index, effects, row, reverb_lengths[index])
            matched.add(index)
        if matched != expected:
            raise ValueError(f"Expected a capture for every factory {label} assignment")

    if demos:
        for index, (part, effects) in enumerate(demos.settings, PATCH_COUNT):
            kind = effects[41]
            route = factory_route(effects, kind) if kind in banks else None
            if not route:
                continue
            cpu = demos.capture(rom, demos.ram, effects)
            cpu.execute()
            check_stereo_delay(effects, *delay_words(cpu.writes), cpu.read(0x20A8AB, 1))
            if route == "system" and effects[92] == 0:
                pad = capture_variation_send_pad(demos.capture, rom, demos.ram, part, effects)
                if post_insert_pad is not None and post_insert_pad != pad:
                    raise ValueError("Stereo delay demo post-insert sends disagree")
                post_insert_pad = pad
            add(index, effects, {"routing": route, "variation_settings": list(effects[41:80]),
                                 "mix_codes": mix_codes(rom, effects, cpu.writes)},
                packed_history_samples(demos.reverb(effects)))
    print(f"Staged {len(records)} stereo delay assignments with {len(configurations)} distinct configurations. "
          f"Maximum combined reverb and stereo delay history: {capacity:,} samples.", flush=True)
    return records, configurations, capacity, post_insert_pad, common_filter


def write_stereo_delay(source, configurations, post_insert_pad, common_filter):
    # Convert the fixed mixer pad to the same scale as the panned dry send.
    pad_gain = 0.0 if post_insert_pad is None else 2 ** ((8 - post_insert_pad) / 16)
    source.write(f"static const float stereo_delay_post_insert_pan = {pad_gain.hex()}f;\n")
    source.write("static const float factory_stereo_delay_filter[2][3] = {" +
                 ", ".join(floats(row) for row in common_filter) + "};\n")
    source.write("static const struct fmpm_stereo_delay_patch factory_stereo_delay_configs[] = {\n")
    for offsets, feedback, damping, secondary, echo in configurations:
        source.write(f"    {{{integers(offsets)}, {integers(feedback)}, "
                     f"{damping}, {secondary}, {str(echo).lower()}}},\n")
    source.write("};\n")

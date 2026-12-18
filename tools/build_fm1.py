#!/usr/bin/env python3
"""Stage the FM-1 app with locally generated VL70-m data and run fm1-base's builder."""

import argparse
import ctypes.util
import hashlib
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from struct import iter_unpack, unpack_from

from capture_factory_delay import (CROSS_DELAY, DELAY_LCR, DELAY_LR, ECHO, VARIATION_SEND, attenuation_gain,
                                   check_filter_words, check_lcr_taps, factory_route, mix_codes as delay_mix_codes,
                                   words as delay_words)
from capture_factory_inserts import (AMP_SIMULATOR, DRIVE_TYPES, POST_MONO_SEND_PAD, capture_amp, capture_variation_send_pad,
                                     capture_variation_mono, drive_gain_words, selected_words, verify_drive_gain)
from fm1_demo_assets import write_demo_assets
from fm1_custom_effect_assets import (DemoEffects, DISTORTION_KEY, REVERB_KEY, VARIATION_INSERT_KEY, VARIATION_KEY, write_lookup)
from fm1_effect_profiles import write_effect_profiles
from fm1_stereo_delay_assets import load_stereo_delay, write_stereo_delay
from fm1_early_ref_assets import load_early_ref, write_early_ref
from fm1_compressor_assets import load_compressor, write_compressor
from fm1_touch_wah_assets import load_touch_wah, write_touch_wah
from fm1_rotary_assets import HISTORY as ROTARY_HISTORY, load_rotary, write_rotary
from fm1_tremolo_assets import HISTORY as TREMOLO_HISTORY, load_tremolo, write_tremolo
from fm1_room3_assets import load_room3, write_room3
from fm1_exciter_assets import load_exciter, write_exciter
from fm1_modulation_assets import write_modulation_assets
from fm1_reverb_record_assets import write_compact_records
from fm1_pitch_change_assets import load_pitch_change, write_pitch_change
from check_reverb_layout import bank_records, packed_history_samples, patch_settings, smallest_equivalent_ring
from native_eq_tables import write_tables as write_native_eq_tables
from internal_factory import write_internal_asset
from pack_factory import PATCH_COUNT, PATCHES_PER_BLOCK, pack, synth_tables, xg_voices


def write_bytes(output, data):
    for start in range(0, len(data), 16):
        output.write("    " + ", ".join(f"0x{byte:02x}" for byte in data[start:start + 16]) + ",\n")


def load_delay_records(bank, settings, rom, center_tap):
    effect_type = DELAY_LCR if center_tap else DELAY_LR
    name = "Delay L/C/R" if center_tap else "Delay L/R"
    key = "delay_lcr" if center_tap else "delay_lr"
    capture = json.loads(bank.read_text())
    if (capture.get("first_coefficient_slot"), capture.get("first_delay_slot")) != ("0x38", "0x1c"):
        raise ValueError(f"Unexpected native {name} bank layout")
    expected = {index: (part, effects, route) for index, (part, effects) in enumerate(settings)
                if (route := factory_route(effects, effect_type))}
    records = {}
    for row in capture[key]:
        index = (row["bank"] - 1) * 128 + row["program"] - 1
        if not 1 <= row["program"] <= 128 or index not in expected or index in records:
            raise ValueError(f"Unexpected or duplicate {name} capture for {row['name']}")
        part, effects, route = expected[index]
        if (row["variation_settings"] != list(effects[41:80]) or row["routing"] != route or
                row["variation_send"] != part[VARIATION_SEND]):
            raise ValueError(f"{name} capture differs from the ROM for {row['name']}")
        words = row["coefficient_words"]
        if len(words) != 56 or any(type(word) is not int or not 0 <= word <= 0xffff for word in words):
            raise ValueError(f"Invalid {name} words for {row['name']}")
        if center_tap:
            offsets = row["delay_words"]
            if len(offsets) != 28 or any(type(word) is not int or not 0 <= word <= 0xffff for word in offsets):
                raise ValueError(f"Invalid {name} delay words for {row['name']}")
            taps = check_lcr_taps(effects, offsets)
            if row["tap_words"] != taps:
                raise ValueError(f"Invalid {name} tap words for {row['name']}")
            check_filter_words(rom, effects, words)
            # Experimental: use the playback offsets recovered for shared
            # Delay L/R register positions and apply the output offset to center.
            ages = [taps["feedback"] + 1, taps["right"] + 6, taps["left"] + 6, taps["center"] + 6]
        else:
            params = [128 * effects[pos] + effects[pos + 1] for pos in range(43, 51, 2)]
            ages = row["effective_ages"]
            if ages != [params[i] * 1129 // 256 + bias for i, bias in ((2, 9), (3, 9), (0, 14), (1, 14))]:
                raise ValueError(f"Invalid {name} tap ages for {row['name']}")
        records[index] = {**row, "effective_ages": ages, "center_tap": center_tap}
    if records.keys() != expected.keys():
        raise ValueError(f"Expected a capture for every factory {name} assignment")
    return records


def write_delay_assets(output, bank, reverb_bank, rom, lcr_bank, modulation=False, demos=None, *,
                       stereo_delay=None, early_ref=None, pitch_change=None, exciter=None, compressor=None,
                       rotary=None, touch_wah=None, tremolo=None, room3=None):
    settings = list(patch_settings(rom))
    records = load_delay_records(bank, settings, rom, center_tap=False)
    if lcr_bank:
        records.update(load_delay_records(lcr_bank, settings, rom, center_tap=True))
    reverbs = bank_records(reverb_bank, b"DENSITY2")
    if len(reverbs) != PATCH_COUNT:
        raise ValueError("Expected a reverb capture for every factory patch")
    reverb_lengths = [packed_history_samples(record) for record in reverbs]
    delay_lengths = {index: max(row["effective_ages"]) for index, row in records.items()}
    shared_length = max(length + delay_lengths.get(index, 0) for index, length in enumerate(reverb_lengths))
    if demos:
        for index, (part, effects) in enumerate(demos.settings, PATCH_COUNT):
            kind = effects[41]
            if kind != DELAY_LR and (kind != DELAY_LCR or not lcr_bank):
                continue
            route = factory_route(effects, kind)
            if route is None:
                continue
            if any(bytes(row["variation_settings"]) == effects[41:80] for row in records.values()):
                continue
            cpu = demos.capture(rom, demos.ram, effects)
            cpu.execute()
            words, offsets = delay_words(cpu.writes)
            check_filter_words(rom, effects, words)
            if kind == DELAY_LCR:
                taps = check_lcr_taps(effects, offsets)
                ages = [taps["feedback"] + 1, taps["right"] + 6, taps["left"] + 6, taps["center"] + 6]
            else:
                params = [128 * effects[pos] + effects[pos + 1] for pos in range(43, 51, 2)]
                ages = [params[i] * 1129 // 256 + bias for i, bias in ((2, 9), (3, 9), (0, 14), (1, 14))]
            history = packed_history_samples(demos.reverb(effects)) + max(ages)
            shared_length = max(shared_length, history)
            records[index] = {"routing": route, "coefficient_words": words, "effective_ages": ages,
                              "center_tap": kind == DELAY_LCR, "mix_codes": delay_mix_codes(rom, effects, cpu.writes),
                              "variation_settings": list(effects[41:80])}
    if stereo_delay:
        banks, research, engine = stereo_delay
        stereo_records, stereo_configs, stereo_history, post_insert_pad, stereo_filter = load_stereo_delay(
            banks, settings, reverb_lengths, rom, research, engine, demos)
        records.update(stereo_records)
        shared_length = max(shared_length, stereo_history)
    if early_ref:
        research, engine, early_ref1, early_ref2, gate_reverb, reverse_gate = early_ref
        early_records, early_configs, early_history = load_early_ref(
            settings, reverb_lengths, rom, research, engine, demos,
            early_ref1=early_ref1, early_ref2=early_ref2, gate_reverb=gate_reverb, reverse_gate=reverse_gate)
        records.update(early_records)
        shared_length = max(shared_length, early_history)
    if pitch_change:
        pitch_records, pitch_configs, pitch_history = load_pitch_change(settings, reverb_lengths, rom, pitch_change)
        records.update(pitch_records)
        shared_length = max(shared_length, pitch_history)
    if exciter:
        exciter_records, exciter_configs = load_exciter(settings, rom, exciter)
        records.update(exciter_records)
    if compressor:
        research, compressor_system = compressor
        compressor_records, compressor_configs = load_compressor(settings, rom, research, system=compressor_system)
        records.update(compressor_records)
    if rotary:
        research, engine = rotary
        rotary_records, rotary_configs = load_rotary(settings, rom, research, engine)
        records.update(rotary_records)
        shared_length = max(shared_length, max(reverb_lengths[index] + ROTARY_HISTORY for index in rotary_records))

    if touch_wah:
        research, wah_system = touch_wah
        wah_records, wah_config = load_touch_wah(settings, rom, research, system=wah_system)
        records.update(wah_records)
    if tremolo:
        research, engine = tremolo
        tremolo_records, tremolo_config = load_tremolo(settings, rom, research, engine)
        records.update(tremolo_records)
        shared_length = max(shared_length, max(reverb_lengths[index] + TREMOLO_HISTORY for index in tremolo_records))
    if room3:
        research, engine = room3
        room3_records, room3_config, history = load_room3(settings, rom, research, engine)
        records.update(room3_records)
        shared_length = max(shared_length, max(reverb_lengths[index] + history for index in room3_records))

    def gain_codes(codes):
        if len(codes) != 2 or any(type(code) is not int or not 0 <= code <= 255 for code in codes):
            raise ValueError("Invalid factory delay attenuation codes")
        return "{" + ", ".join(map(str, codes)) + "}"

    with output.open("w", encoding="ascii") as source:
        # Keep only the coefficient slots read by the C Delay L/R and L/C/R filters.
        slots = [0x3B, 0x3C, 0x3D, 0x50, 0x51, 0x52, 0x57, 0x6F]
        if lcr_bank:
            slots += [0x38, 0x43, 0x45, 0x4D, 0x4E, 0x5D, 0x62, 0x63]
        source.write("static const uint8_t factory_delay_word_slots[] = {" +
                     ", ".join(hex(slot - 0x38) for slot in slots) + "};\n")
        source.write(f"enum {{ FACTORY_EFFECT_HISTORY_SAMPLES = {shared_length} }};\n")
        source.write("static const uint8_t factory_delay_index[256] = {\n")
        for row, index in enumerate(sorted(records), 1):
            if index < PATCH_COUNT:
                source.write(f"    [{index}] = {row},\n")
        source.write("};\nstatic const struct fmpm_delay_patch factory_delay_patches[] = {\n")
        for index in sorted(records):
            row = records[index]
            mix = row["mix_codes"]
            source.write("    {\n")
            if row.get("stereo"):
                source.write(f"        .stereo = {row['stereo']},\n")
            elif row.get("early_ref"):
                source.write(f"        .early_ref = {row['early_ref']},\n")
                if row["reflection_return"]:
                    source.write("        .reflection_return = true,\n")
            elif row.get("pitch"):
                source.write(f"        .pitch = {row['pitch']},\n")
            elif row.get("exciter"):
                source.write(f"        .exciter = {row['exciter']},\n")
            elif row.get("compressor"):
                source.write(f"        .compressor = {row['compressor']},\n")
            elif row.get("touch_wah"):
                source.write(f"        .touch_wah = {row['touch_wah']},\n")
            elif row.get("rotary"):
                source.write(f"        .rotary = {row['rotary']},\n")
            elif row.get("tremolo"):
                source.write("        .tremolo = true,\n")
            elif row.get("room3"):
                source.write("        .room3 = true,\n")
            else:
                source.write("        .words = {" +
                             ", ".join(f"0x{row['coefficient_words'][slot - 0x38]:04x}" for slot in slots) + "},\n")
                source.write("        .ages = {" + ", ".join(map(str, row["effective_ages"])) + "},\n")
            source.write(f"        .system = {str(row['routing'] == 'system').lower()},\n")
            if row.get("center_tap"):
                source.write("        .center_tap = true,\n")
            fields = ("dry", "wet", "return", "to_reverb")
            if modulation:
                fields += ("to_chorus",)
            source.write("        .gains = {" + ", ".join(gain_codes(mix[field]) for field in fields) + "},\n")
            source.write("    },\n")
        source.write("};\n")
        if stereo_delay:
            write_stereo_delay(source, stereo_configs, post_insert_pad, stereo_filter)
        if early_ref:
            write_early_ref(source, early_configs)
        if pitch_change:
            write_pitch_change(source, pitch_configs)
        if exciter:
            write_exciter(source, exciter_configs)
        if compressor:
            write_compressor(source, compressor_configs)
        if rotary:
            write_rotary(source, rotary_configs)
        if touch_wah:
            write_touch_wah(source, wah_config)
        if tremolo:
            write_tremolo(source, tremolo_config)
        if room3:
            write_room3(source, room3_config)
        if demos:
            write_lookup(source, "custom_delay_lookup", VARIATION_KEY,
                         [(bytes(41) + bytes(records[index]["variation_settings"]), row)
                          for row, index in enumerate(sorted(records), 1)])


def write_eq_assets(output, bank, rom):
    capture = json.loads(bank.read_text())
    if (capture.get("coefficient_port"), capture.get("first_coefficient_slot")) != ("0x0c", "0x88"):
        raise ValueError("Unexpected native insert bank layout")
    settings = [effects for _, effects in patch_settings(rom)]
    expected = {index: (effects[80:82], effects[82:92] + effects[98:104])
                for index, effects in enumerate(settings) if effects[80] == 76 and effects[92] == 0}
    coefficients = validate_eq_records(capture["inserts"], expected)
    # Older capture files contain the distortion-slot bank alone.
    if "variation_eq" in capture:
        expected = {index: (effects[41:43], effects[44:57:2])
                    for index, effects in enumerate(settings) if effects[41] == 76 and effects[67:69] == b"\0\0"}
        variation = validate_eq_records(capture["variation_eq"], expected, "0x70")
        if coefficients.keys() & variation.keys():
            raise ValueError("The factory bank contains multiple mono EQ inserts in a single voice")
        coefficients.update(variation)
    with output.open("w", encoding="ascii") as source:
        source.write("static const uint8_t factory_eq_programs[] = {\n")
        source.write("    " + ", ".join(map(str, sorted(coefficients))) + ",\n")
        source.write("};\nstatic const uint16_t factory_eq_words[][FMPM_NATIVE_INSERT_WORDS] = {\n")
        for index in sorted(coefficients):
            source.write("    {" + ", ".join(f"0x{word:04x}" for word in coefficients[index]) + "},\n")
        source.write("};\n")
        write_native_eq_tables(source, rom)


def validate_eq_records(records, expected, first_slot="0x88"):
    coefficients = {}
    for record in records:
        if record["type"] != "3-band EQ":
            continue
        program = record["program"]
        index = (record["bank"] - 1) * 128 + program - 1
        effects = expected.get(index)
        if not 1 <= program <= 128 or effects is None or index in coefficients:
            raise ValueError(f"Unexpected or duplicate EQ assignment for {record['name']}")
        effect_type, params = effects
        if (record["type_bytes"] != list(effect_type) or record["parameters"] != list(params) or
                record.get("first_coefficient_slot", "0x88") != first_slot):
            raise ValueError(f"EQ parameters disagree with the ROM for {record['name']}")
        words = record["coefficient_words"]
        if len(words) != 24 or any(type(word) is not int or not 0 <= word <= 0xffff for word in words):
            raise ValueError(f"Invalid EQ coefficient words for {record['name']}")
        coefficients[index] = words
    if coefficients.keys() != expected.keys():
        raise ValueError("Expected captured coefficients for every factory 3-band EQ assignment")
    return coefficients


def write_software_shape(source, software, amp):
    demos = bank_records(software, b"MEGDEMO1")
    if amp:
        demo = next((row for row in demos if row[41] == AMP_SIMULATOR and row[46] == 3), None)
        start, name = 104, "amp"
    else:
        demo = next((row for row in demos if row[80] == 74 and row[-4] == 6), None)
        start, name = 104 + 2 * (768 + 192) * 4, "drive"
    if not demo:
        raise ValueError(f"Missing the archived Yamaha software {name} setup")
    stages = (0x87, 0x8a, 0x8d, 0x90)
    slots = (*stages, *range(0x91, 0x97), 0xa1)
    shape = {slot: unpack_from("<f", demo, start + 16 * slot)[0] for slot in slots}
    if (any(not math.isfinite(value) or value < 0 for value in shape.values()) or
            any(shape[slot] == 0 for slot in (*stages, 0xa1, 0x96))):
        raise ValueError("Invalid archived software clipping coefficients")
    count = "FMPM_AMP_SHAPE_COEFFICIENTS" if amp else "FMPM_INSERT_COEFFICIENTS"
    source.write(f"static const float factory_{name}_shape[{count}] = {{\n")
    for slot, value in shape.items():
        position = "" if amp else f"[0x{slot:02x} - FMPM_INSERT_FIRST_COEFFICIENT] = "
        source.write(f"    {position}{value.hex()}f,\n")
    source.write("};\n")


# MEG drive and level words from the corrected MU2000 sweep. Match the
# algorithm and saved parameters, including Edge, in either insert slot.
MEG_DRIVE_SETTINGS = {
    (74, 0, 99, 14, 71, 56, 88, 0, 46, 72, 18, 127, 120): (25697, 132),
    (74, 0, 1, 24, 65, 45, 83, 0, 41, 67, 10, 127, 120): (956, 1341),
    (73, 0, 1, 15, 68, 53, 64, 24, 52, 74, 10, 127, 120): (956, 797),
    (74, 0, 33, 24, 64, 45, 114, 0, 41, 63, 10, 127, 120): (9035, 221),  # Whizzer
    (73, 0, 15, 20, 72, 53, 85, 0, 43, 74, 10, 127, 120): (4490, 123),  # SimpleBa
    (73, 0, 36, 22, 65, 58, 127, 0, 35, 61, 10, 127, 120): (9792, 275),  # Blue
    (73, 0, 6, 20, 71, 54, 127, 0, 43, 69, 10, 62, 120): (2218, 583),  # AnaSquid
    (73, 0, 20, 20, 72, 53, 101, 0, 43, 67, 10, 127, 120): (5753, 174),  # AnaWave
    (73, 0, 6, 4, 69, 60, 90, 0, 43, 64, 10, 114, 120): (2218, 293),  # AnaWurl
    (74, 0, 1, 30, 66, 45, 85, 0, 53, 76, 10, 127, 120): (956, 1407),  # YamaBass
    (73, 0, 21, 20, 72, 52, 73, 0, 43, 74, 10, 49, 120): (6005, 90),  # BassCab
    (73, 0, 25, 20, 72, 53, 64, 0, 43, 74, 10, 127, 120): (7015, 69),  # Suedhead
    (74, 0, 2, 16, 52, 50, 107, 0, 52, 66, 10, 114, 120): (1208, 1396),  # FunkyGtr
    (74, 0, 127, 24, 68, 45, 122, 0, 37, 72, 10, 127, 120): (32767, 254),  # Carlos
    (73, 0, 47, 20, 72, 52, 100, 0, 44, 74, 10, 127, 120): (12569, 170),  # Destiny
    (73, 0, 4, 20, 72, 53, 80, 0, 43, 74, 10, 127, 120): (1713, 388),  # SynSkex
    (74, 0, 26, 24, 68, 50, 106, 0, 41, 62, 43, 76, 120): (7268, 191),  # Claribo
    (73, 0, 19, 4, 72, 60, 30, 0, 43, 74, 10, 80, 120): (5500, 15),  # Edgeopho
}


def write_drive_assets(output, bank, rom, software, demos=None):
    capture = json.loads(bank.read_text())
    expected = {}
    settings = list(patch_settings(rom))
    for index, (_, effects) in enumerate(settings):
        if effects[80] in DRIVE_TYPES and effects[92] == 0:
            expected[index] = (effects[80:82], effects[82:92], "0x88")
        if effects[41] in DRIVE_TYPES and effects[67:69] == b"\0\0":
            if index in expected:
                raise ValueError("Expected at most one drive insert per factory patch")
            expected[index] = (effects[41:43], effects[44:63:2], "0x70")
    records = {}
    for row in (*capture["inserts"], *capture["variation_drive"]):
        if row["type"] not in ("Distortion", "Overdrive"):
            continue
        program = row["program"]
        index = (row["bank"] - 1) * 128 + program - 1
        if not 1 <= program <= 128 or index not in expected or index in records:
            raise ValueError(f"Unexpected or duplicate drive capture for {row['name']}")
        kind, parameters, slot = expected[index]
        words = row["coefficient_words"]
        codes = row["dry_wet_codes"] if slot == "0x70" else [row["r9_75"], row["r9_7d"]]
        if (row["type_bytes"] != list(kind) or row["parameters"][:10] != list(parameters) or
                row.get("first_coefficient_slot", "0x88") != slot or len(words) != 24 or
                any(type(word) is not int or not 0 <= word <= 65535 for word in words)):
            raise ValueError(f"Drive settings disagree with the ROM for {row['name']}")
        verify_drive_gain(rom, parameters, words, codes)
        records[index] = (words, codes)
    if records.keys() != expected.keys():
        raise ValueError("Expected captured coefficients for every factory drive insert")
    if demos:
        settings += demos.settings
        for index, (_, effects) in enumerate(demos.settings, PATCH_COUNT):
            if effects[80] in DRIVE_TYPES and effects[92] == 0:
                cpu = demos.capture(rom, demos.ram, effects)
                cpu.execute()
                words = selected_words(cpu.writes)
                records[index] = (words[:24], words[24:26])
            elif effects[41] in DRIVE_TYPES and effects[67:69] == b"\0\0":
                row = capture_variation_mono(demos.capture, rom, demos.ram, effects)
                records[index] = (row["coefficient_words"], row["dry_wet_codes"])

    with output.open("w", encoding="ascii") as source:
        write_software_shape(source, software, amp=False)
        source.write("static const struct fmpm_meg_drive_config factory_drive_meg[] = {\n")
        for key, (drive, level) in MEG_DRIVE_SETTINGS.items():
            source.write(f"    {{{drive}, {level}, {int(key[0] == 73)}}},\n")
        source.write("};\n")
        profiles = {key: index for index, key in enumerate(MEG_DRIVE_SETTINGS, 1)}
        source.write("static const uint8_t factory_drive_programs[] = {\n")
        source.write("    " + ", ".join(str(i) for i in sorted(records) if i < PATCH_COUNT) + ",\n")
        source.write("};\nstatic const struct fmpm_drive_patch factory_drive_patches[] = {\n")
        for index in sorted(records):
            words, codes = records[index]
            _, effects = settings[index]
            if effects[80] in DRIVE_TYPES and effects[92] == 0:
                key = effects[80:92] + effects[98:99]
            else:
                key = effects[41:43] + effects[44:63:2] + effects[74:75]
            profile = profiles.get(tuple(key), 0)
            words_text = ", ".join(f"0x{word:04x}" for word in words)
            gains_text = ", ".join(f"{attenuation_gain(code).hex()}f" for code in codes)
            source.write(f"    {{{{{words_text}}}, {gains_text}, {profile}}},\n")
        source.write("};\n")
        if demos:
            distortion, variation = [], []
            for row, index in enumerate(sorted(records), 1):
                effects = settings[index][1]
                (distortion if effects[80] in DRIVE_TYPES and effects[92] == 0 else variation).append((effects, row))
            write_lookup(source, "custom_drive_lookup", DISTORTION_KEY, distortion)
            write_lookup(source, "custom_variation_drive_lookup", VARIATION_INSERT_KEY, variation)


# Stock MU2000 drive and level words for the measured Amp Simulator settings.
# Include the saved Edge value so other captures keep their own clipping curve.
BASSCAB_AMP_SETTINGS = (75, 0, 11, 3, 50, 100, 74, 100, 10, 0, 0, 78, 112)
MEG_AMP_SETTINGS = {
    (75, 0, 6, 3, 54, 92, 64, 28, 66, 46, 64, 127, 112): (2218, 306),  # OsciLead
    (75, 0, 8, 0, 49, 122, 74, 100, 10, 0, 0, 127, 112): (2723, 357),  # RockBass
    (75, 0, 11, 3, 54, 100, 64, 28, 64, 46, 64, 127, 112): (3481, 170),  # Box Bass
    BASSCAB_AMP_SETTINGS: (3481, 170),
    (75, 0, 7, 3, 52, 75, 10, 28, 64, 46, 64, 127, 112): (2471, 163),  # Comp Gtr
    (75, 0, 27, 3, 55, 99, 10, 0, 10, 0, 0, 127, 112): (7520, 167),  # Gonzo
    (75, 0, 10, 3, 60, 127, 74, 100, 10, 0, 0, 127, 112): (3228, 275),  # Edgeopho
}


def write_amp_assets(output, bank, rom, software, demos=None):
    settings = list(patch_settings(rom))
    expected = {index: effects for index, (_, effects) in enumerate(settings)
                if effects[41] == AMP_SIMULATOR and (effects[67:69] == b"\0\0" or (effects[67] == 1 and effects[63]))}
    records = {}
    for row in json.loads(bank.read_text())["variation_amp"]:
        program = row["program"]
        index = (row["bank"] - 1) * 128 + program - 1
        if not 1 <= program <= 128 or index not in expected or index in records:
            raise ValueError(f"Unexpected or duplicate Amp Simulator capture for {row['name']}")
        effects = expected[index]
        system = effects[67] == 1
        params = effects[44:63:2]
        dry_wet = [255, 0] if system else [rom[0xC6570 + params[9]], min(255, 16 + rom[0xC65F0 + params[9]])]
        returns = ([min(255, rom[0xC64F0 + effects[63]] + rom[table + effects[64]]) for table in (0xC6570, 0xC65F0)]
                   if system else [255, 255])
        words, input_words = row["coefficient_words"], row["input_words"]
        send_code = row["post_insert_send_code"] if system else None
        if system and ((send_code is not None) != (effects[92] == 0) or
                       (send_code is not None and (type(send_code) is not int or not 0 <= send_code < 255))):
            raise ValueError(f"Amp Simulator has an invalid post-insert send for {row['name']}")
        if (row["type_bytes"] != list(effects[41:43]) or row["parameters"] != list(params) or
                row["system"] != system or row["first_coefficient_slot"] != "0x70" or
                row["dry_wet_codes"] != dry_wet or row["return_codes"] != returns or row["to_reverb_codes"] != [255, 255] or
                len(words) != 24 or len(input_words) != 5 or
                any(type(word) is not int or not 0 <= word <= 65535 for word in (*words, *input_words)) or
                (words[0], words[1], words[7]) != drive_gain_words(rom, params[0], params[3])):
            raise ValueError(f"Amp Simulator settings disagree with the ROM for {row['name']}")
        records[index] = row
    if records.keys() != expected.keys():
        raise ValueError("Expected captured coefficients for every factory Amp Simulator assignment")
    if demos:
        settings += demos.settings
        for index, (part, effects) in enumerate(demos.settings, PATCH_COUNT):
            if effects[41] == AMP_SIMULATOR and (effects[67:69] == b"\0\0" or effects[67] == 1):
                entry = capture_amp(demos.capture, rom, demos.ram, effects)
                if entry["system"]:
                    entry["post_insert_send_code"] = capture_variation_send_pad(demos.capture, rom, demos.ram, part, effects)
                records[index] = entry

    with output.open("w", encoding="ascii") as source:
        write_software_shape(source, software, amp=True)
        source.write("static const struct fmpm_meg_amp_config factory_amp_meg[] = {\n")
        for key, (drive, level) in MEG_AMP_SETTINGS.items():
            source.write(f"    {{{drive}, {level}, {int(key[3] == 3)}, {int(key == BASSCAB_AMP_SETTINGS)}}},\n")
        source.write("};\n")
        profiles = {key: index for index, key in enumerate(MEG_AMP_SETTINGS, 1)}
        source.write("static const uint8_t factory_amp_programs[] = {\n")
        source.write("    " + ", ".join(str(i) for i in sorted(records) if i < PATCH_COUNT) + ",\n")
        source.write("};\nstatic const struct fmpm_amp_patch factory_amp_patches[] = {\n")
        for index in sorted(records):
            row = records[index]
            effects = settings[index][1]
            key = effects[41:43] + effects[44:63:2] + effects[74:75]
            profile = profiles.get(tuple(key), 0)
            source.write("    {\n")
            for field, key in (("words", "coefficient_words"), ("input", "input_words")):
                words = ", ".join(f"0x{word:04x}" for word in row[key])
                source.write(f"        .{field} = {{{words}}},\n")
            dry, wet = (attenuation_gain(code).hex() + "f" for code in row["dry_wet_codes"])
            gains = ", ".join(attenuation_gain(code).hex() + "f" for code in row["return_codes"])
            source.write(f"        .system = {str(row['system']).lower()}, .meg_profile = {profile}, "
                         f".dry = {dry}, .wet = {wet},\n")
            if row.get("post_insert_send_code") is not None:
                # Normalize against the center stereo pair for the other part send.
                gain = 2 ** ((8 - row["post_insert_send_code"]) / 16)
                source.write(f"        .post_insert_send_gain = {gain.hex()}f,\n")
            source.write(f"        .return_gain = {{{gains}}},\n    }},\n")
        source.write("};\n")
        if demos:
            write_lookup(source, "custom_amp_lookup", VARIATION_KEY,
                         [(settings[index][1], row) for row, index in enumerate(sorted(records), 1)])


def check_smoother_layout(initial):
    base = 0xC00937C0
    fast_start, fast_end = 0xC0093F68, 0xC0093FD8
    slow_start, slow_end = 0xC00945C8, 0xC0094750
    indices = (130, 165, 117, 74, 138, 106, 7, 22, 24, 164, 148, 149, 151, 152)
    rates = (1, 1, 1, 1, 1, 2, 1, 4, 4, 5, 4, 4, 4, 4)
    if len(initial) != 5848:
        raise ValueError("Unexpected bundled DSP image size")

    def word(address):
        return unpack_from("<I", initial, address - base)[0]

    fast = tuple(iter_unpack("<II", initial[fast_start - base:fast_end - base]))
    slow = tuple(iter_unpack("<II", initial[slow_start - base:slow_end - base]))
    if (word(0xC0094498) != fast_end or word(0xC0094D4C) != slow_start or
            word(0xC0094AF8) != slow_end or fast != tuple(zip(indices, rates)) or
            any(index >= 166 or index in indices or rate != 7 for index, rate in slow)):
        raise ValueError("The bundled DSP image does not match the FM-1 smoother schedule")


def write_dsp_constants(output, locations, initial):
    """Expose the fixed words in the bundled DSP prefix to the C optimizer."""
    rows = []
    for line in locations.read_text(encoding="ascii").splitlines():
        fields = line.split()
        if len(fields) != 3 or fields[0] != "#define" or not fields[1].startswith("CONSTANT_"):
            continue
        name, address = fields[1:]
        if not address.startswith("0x"):
            continue  # Initialized voice latches can change during playback.
        offset = int(address.removesuffix("u"), 16) - 0xC00937C0
        if offset % 4 or not 0 <= offset <= len(initial) - 4:
            raise ValueError(f"DSP constant {name} lies outside the initialization image")
        word = unpack_from("<I", initial, offset)[0]
        rows.append(f"    case {name}: return UINT32_C(0x{word:08x});\n")
    output.write_text("/* Generated from the bundled DSP initialization image. */\n" + "".join(rows), encoding="ascii")


def write_assets(output, bank, tables, initial, post, breath_curves, wx_expand, pan_codes, volume_codes, aliases, sends):
    sends = list(iter_unpack("<HH", sends.read_bytes()))
    if len(sends) != 128:
        raise ValueError("Expected 128 captured reverb and stereo send gains")
    with output.open("w", encoding="ascii") as source:
        source.write("/* Generated from local VL70-m data. */\n")
        for name, data in (("factory_bank", bank), ("factory_initial", initial), ("factory_post", post)):
            source.write(f"static const uint8_t {name}[] = {{\n")
            write_bytes(source, data)
            source.write("};\n\n")
        source.write("static const uint8_t factory_breath_curves[33][128] = {\n")
        for first in range(0, len(breath_curves), 128):
            source.write("    {\n")
            write_bytes(source, breath_curves[first:first + 128])
            source.write("    },\n")
        source.write("};\n\n")
        source.write("static const uint8_t factory_wx_expand[128] = {\n")
        write_bytes(source, wx_expand)
        source.write("};\n\n")
        source.write("static const float factory_pan_gains[128] = {\n")
        for code in pan_codes:
            gain = 0.0 if code == 255 else 2 ** ((8 - code) / 16)
            source.write(f"    {gain.hex()}f,\n")
        source.write("};\n\n")
        source.write("static const uint8_t factory_volume_codes[128] = {\n")
        write_bytes(source, volume_codes)
        source.write("};\nstatic const float factory_mixer_fraction[16] = {\n")
        for code in range(16):
            source.write(f"    {attenuation_gain(code).hex()}f,\n")
        source.write("};\n\n")
        source.write("static const uint16_t factory_send_gains[128][2] = {\n")
        for mono, stereo in sends:
            source.write(f"    {{{mono}, {stereo}}},\n")
        source.write("};\n\n")
        source.write("static const struct fmpm_xg_voice factory_xg_voices[] = {\n")
        for program, mask, variants in aliases:
            targets = ", ".join(map(str, variants))
            source.write(f"    {{{program}, 0x{mask:02x}, {{{targets}}}}},\n")
        source.write("};\n\n")
        source.write(
            "static const union {\n"
            "    struct fmpm_synth_tables typed;\n"
            f"    uint8_t bytes[{len(tables)}];\n"
            "} factory_tables = {.bytes = {\n"
        )
        write_bytes(source, tables)
        source.write(
            "}};\n"
            '_Static_assert(sizeof(factory_tables.bytes) == sizeof(factory_tables.typed), "Synth tables");\n'
            '_Static_assert(sizeof(factory_initial) == FMPM_DSP_INIT_BYTES, "Synthesis image");\n'
            '_Static_assert(sizeof(factory_post) == FMPM_DSP_POST_BYTES, "Postprocessor image");\n'
        )


def write_reverb_assets(output, bank, packed=False, rom=None, demos=None, *, compact=False, post_mono_send=False):
    records = bank_records(bank, b"DENSITY2")
    if len(records) != PATCH_COUNT or any(smallest_equivalent_ring(record) > 32768 for record in records):
        raise ValueError("Expected a factory reverb record for every patch that fits the compact ring")
    extras = [demos.reverb(effects) for _, effects in demos.settings] if demos else []
    unique = list(dict.fromkeys(records + extras))
    indices = {record: index for index, record in enumerate(unique)}
    with output.open("w", encoding="ascii") as source:
        if packed:
            capacity = max(map(packed_history_samples, unique))
            source.write(f'_Static_assert(FMPM_REVERB_SAMPLES >= {capacity}, "Factory reverb histories");\n')
        source.write("static const uint8_t factory_reverb_index[] = {\n")
        write_bytes(source, bytes(indices[record] for record in records))
        source.write("};\n")
        if compact:
            write_compact_records(source, unique, write_bytes)
        else:
            source.write("static const uint8_t factory_reverb_records[][FMPM_REVERB_RECORD_BYTES] = {\n")
            for record in unique:
                source.write("    {\n")
                write_bytes(source, record)
                source.write("    },\n")
            source.write("};\n")
        if demos:
            settings = list(patch_settings(rom)) + demos.settings
            write_lookup(source, "custom_reverb_lookup", REVERB_KEY,
                         [(effects, indices[record] + 1) for (_, effects), record in zip(settings, records + extras)])
        if post_mono_send:
            source.write(f"enum {{ FMPM_POST_MONO_SEND_PAD = {POST_MONO_SEND_PAD} }};\n")
        if demos or post_mono_send:
            source.write("static const uint8_t factory_effect_levels[128] = {\n")
            write_bytes(source, rom[0xC64F0:0xC6570])
            source.write("};\n")
        if demos:
            source.write("static const uint8_t custom_effect_pan[128] = {\n")
            write_bytes(source, rom[0xC6570:0xC65F0])
            source.write("};\n")


def generate_pressure_table(project, layout, research):
    compiler = os.environ.get("CC", "cc")
    generator = layout / "gen_pressure_table"
    subprocess.run([compiler, "-std=c11", "-O2", "-ffp-contract=off",
                    str(project / "tools" / "gen_pressure_table.c"), "-o", str(generator)], check=True)
    image = research / "analysis" / "dsp" / "piecewise_lookup_tables" / "lookup_ram.bin"
    command = [str(generator)]
    if image.is_file():
        command.append(str(image))
    output_path = layout / "core" / "dsp" / "generated_pressure.inc"
    generated = subprocess.run(command, capture_output=True)
    sys.stderr.buffer.write(generated.stderr)
    generated.check_returncode()
    output_path.write_bytes(generated.stdout)


def stage_platform(source, destination, *, bluetooth_audio=False, demo_playback=False):
    """Stage MIDI session handling and the audio timing readout."""
    shutil.copytree(source, destination, dirs_exist_ok=True,
                    ignore=shutil.ignore_patterns(".git", ".venv", ".toolchain", "build", "__pycache__"))

    def patch(relative, *replacements):
        path = destination / relative
        contents = path.read_text()
        for before, after in replacements:
            if after in contents:
                continue
            if contents.count(before) != 1:
                raise ValueError(f"Unrecognised {relative}. Use the fm1-base checkout identified in README.md.")
            contents = contents.replace(before, after)
        path.write_text(contents)

    def active_sensing(byte):
        statuses = f"{byte} == 0xF8u || {byte} == 0xFAu || {byte} == 0xFBu || {byte} == 0xFCu"
        return statuses, statuses + f" || {byte} == 0xFEu"

    if bluetooth_audio:
        # AC79 can corrupt a register when a 64-bit multiply is inlined
        # beside loads. Split the SBC product and keep the ECC product out of line.
        patch("bt/br/sbc/sbc_dct.h",
              ("  s32OutLow = (int32_t)(((int64_t)(s16In2) * (int64_t)(s32In1)) >> 15);",
               "  s32OutLow = fm1_sbc_mul_q15((s16In2), (s32In1));"),
              ('#include "sbc_enc_func_declare.h"',
               '''#include "sbc_enc_func_declare.h"

static inline int32_t fm1_sbc_mul_q15(int32_t a, int32_t b)
{
    /* The coefficient fits in 16 bits. Split the signal so the result is
     * exactly the signed 64-bit product shifted right by 15. */
    uint32_t high = (uint32_t)a * (uint32_t)(b >> 15);
    int32_t low = a * (int32_t)((uint32_t)b & 0x7fffu);
    return (int32_t)(high + (uint32_t)(low >> 15));
}'''))
        product = ("    uECC_dword_t p = (uECC_dword_t)a * b;\n"
                   "    uECC_dword_t r01 = ((uECC_dword_t)(*r1) << uECC_WORD_BITS) | *r0;\n")
        out_of_line = product.replace("(uECC_dword_t)a * b", "fm1_uecc_product(a, b)")
        patch("bt/br/uECC.c",
              (product + "    r01 += p;", out_of_line + "    r01 += p;"),
              (product + "    *r2 += (p >> (uECC_WORD_BITS * 2 - 1));",
               out_of_line + "    *r2 += (p >> (uECC_WORD_BITS * 2 - 1));"),
              ("static void muladd(uECC_word_t a,",
               '''static __attribute__((noinline)) uECC_dword_t fm1_uecc_product(uECC_word_t a, uECC_word_t b)
{
    return (uECC_dword_t)a * b;
}

static void muladd(uECC_word_t a,'''))

        app_dir = Path(__file__).resolve().parents[1] / "fm1"
        for name in ("a2dp_feed.h", "a2dp_refill.h"):
            shutil.copyfile(app_dir / name, destination / "device" / name)
        patch("device/bt_own_audio.c",
              ("/* ---- the render's output",
               '#include "a2dp_feed.h"\n\n/* ---- the render\'s output'),
              ("    int on = 0;\n    for (k = 0; k < n; k += m) {",
               """    int on = 0;
#if BA_KEEP
    if (own_bta_keep_block(o, n))
        return 1;
#endif
    for (k = 0; k < n; k += m) {"""))
        patch("device/main_fm1.c",
              ("            if (bta_streamed) {                     /* Bluetooth audio streams:",
               "#if !FM1B_AUDIO_ASIDE || !FM1B_AUDIO_AHEAD\n"
               "            if (bta_streamed) {                     /* Bluetooth audio streams:"),
              ("                    o[2u * k + i] = 0;\n            }\n#endif",
               "                    o[2u * k + i] = 0;\n            }\n#endif\n#endif"),
              ("void fm1_alnk0_irq(void)",
               '#if FM1B_AUDIO_ASIDE\n#include "a2dp_refill.h"\n#endif\n\nvoid fm1_alnk0_irq(void)'),
              ("        ok = audio_commit(half);                    /* the block rendered last time */",
               """#if FM1B_BT_AUDIO
        ok = audio_commit_bluetooth(half, bta_streamed);
#else
        ok = audio_commit(half);                    /* the block rendered last time */
#endif"""),
              ("""            if (++behind >= 2u) {                   /* (two in a row: that half dropped, as without the lookahead,
                                                     * so the main loop gets its time; without this it starved) */""",
               """#if FM1B_BT_AUDIO
            /* The A2DP queue can absorb a delayed refill while I2S is
             * muted. If DMA advanced once, the pending half is still
             * recoverable. If it wrapped, an event has been lost. */
            if (bta_streamed && fm1_audio_free_half() != half) {
                behind = 0;
            } else if (bta_streamed || ++behind >= 2u) {
#else
            if (++behind >= 2u) {
#endif"""))

    if demo_playback:
        patch("device/main_fm1.c", (
            "                fm1_audio_ack_half();\n                behind = 0;",
            "                unsigned skipped = fm1_audio_free_half() == half ? 2u : 1u;\n"
            "                fm1_audio_ack_half();\n"
            "                fmpm_demo_skip_output(skipped * HALF_FRAMES);\n"
            "                behind = 0;",
        ))

    patch("tools/build.py", (
        '            units.append(("cc", *o2, *o2_more, *inc(f.parent), *ir_out, f,',
        '            unit_opt = ["-O3"] if f.relative_to(APP).as_posix() in CONF.get("o3", ()) else []\n'
        '            units.append(("cc", *o2, *o2_more, *unit_opt, *inc(f.parent), *ir_out, f,',
    ))

    patch("host/plat_host.c", ('''    if (!ok || n - 2u > HOST_SX_MAX)
        return 0;                                 /* (a status byte inside, or too long: the device drops it) */
''', '''    if (!ok || n - 2u > HOST_SX_MAX)
        return 0;                                 /* (a status byte inside, or too long: the device drops it) */
#ifdef FMPM_VOICE_EDIT_PACKET
    uint32_t edit = FMPM_VOICE_EDIT_PACKET(raw, n);
    if (edit) {
        if (mi_w - mi_r >= MQ)
            return 1;
        min_q[mi_w % MQ] = edit;
        min_port[mi_w++ % MQ] = PORT_USB;
        return 0;
    }
#endif
'''))

    patch("device/unity.c", ('#include "storage.c"', '''#include "storage.c"
#ifdef FMPM_CUSTOM_STORE_VIEW
/* Main-loop lookup. A/B saves replace the other copy, so the published
 * pointer stays readable until the app publishes the new one. */
const uint8_t *FMPM_CUSTOM_STORE_VIEW(uint32_t object, uint32_t length)
{
    st_hdr_t header;
    int copy = st_current(object, &header);
    return copy >= 0 && header.len == length
        ? plat_data(st_sector(object, (uint32_t)copy) + ST_PAYLOAD_OFF) : 0;
}
#endif'''))

    patch("device/midi_uart.c", active_sensing("b"),
          ("static void um_byte(uint32_t b)",
           """#ifdef FMPM_VOICE_EDIT_PACKET
static uint8_t trs_voice_edit[10], trs_voice_edit_used;
#endif

static void um_byte(uint32_t b)"""),
          ("    if (b & 0x80u) {\n        um.sysex =",
           """#ifdef FMPM_VOICE_EDIT_PACKET
    if (b == 0xF0u) {
        trs_voice_edit[0] = (uint8_t)b;
        trs_voice_edit_used = 1;
    } else if (um.sysex && trs_voice_edit_used < sizeof trs_voice_edit && (b < 0x80u || b == 0xF7u)) {
        trs_voice_edit[trs_voice_edit_used++] = (uint8_t)b;
        if (b == 0xF7u) {
            uint32_t packet = FMPM_VOICE_EDIT_PACKET(trs_voice_edit, trs_voice_edit_used);
            if (packet && !um_put(packet))
                um.drops++;
        }
    }
#endif
    if (b & 0x80u) {
        um.sysex ="""),
          ("static int um_put(uint32_t pkt)",
           """static volatile uint32_t midi_trs_end;
static volatile uint8_t midi_trs_lost;

static void uart_midi_stream_lost(void)
{
    midi_trs_end = mi_w;
    RING_PUBLISH();
    midi_trs_lost = 1;
}

static int um_put(uint32_t pkt)"""),
          ("    if (mi_w - mi_r >= MQ)\n        return 0;",
           "    if (mi_w - mi_r >= MQ) {\n"
           "        if (((pkt >> 8) & 0xffu) < 0xf0u)\n"
           "            uart_midi_stream_lost();\n"
           "        return 0;\n"
           "    }"),
          ("        um.drops += um.pend - UM_RING;",
           "        uart_midi_stream_lost();\n"
           "        um.drops += um.pend - UM_RING;"),
          ("    midi_in_q[mi_w % MQ] = pkt | 0x10u;",
           "    uint32_t at = mi_w % MQ;\n"
           "    midi_in_source[at] = 2u;                 /* USB session cleanup needs the true source. */\n"
           "    midi_in_q[at] = pkt | 0x10u;"))
    patch("bsp/chip/usb.c", active_sensing("st"),
          ("    if ((b & 0x80u) && b != 0xF0u && b != 0xF7u) {\n        usb.sx_on = 0;",
           "    if ((b & 0x80u) && b != 0xF0u && b != 0xF7u) {\n"
           "#ifdef FMPM_CUSTOM_USB_RESET\n"
           "        if (usb.sx_on)\n            FMPM_CUSTOM_USB_RESET();\n"
           "#endif\n"
           "        usb.sx_on = 0;"),
          ("    if (b == 0xF7) {\n        uint32_t i, ok = usb.sx_len == 6u;",
           """    if (b == 0xF7) {
#ifdef FMPM_VOICE_EDIT_PACKET
        uint32_t edit = FMPM_VOICE_EDIT_PACKET(usb.sysex, usb.sx_len);
        if (edit) {
            midi_enqueue(edit, 1u);
            usb.sx_on = 0;
#if FELUCCA_OTA
            sx_collect = 0;
#endif
            return;
        }
#endif
        uint32_t i, ok = usb.sx_len == 6u;"""),
          ("static volatile uint8_t midi_usb_lost;", "static volatile uint32_t midi_usb_end;\n"
           "static volatile uint8_t midi_usb_lost;"),
          ("static uint32_t usb_retry_ms;", "static void midi_usb_session_ended(void)\n{\n"
           "#ifndef FELUCCA_LOADER\n"
           "#ifdef FMPM_CUSTOM_USB_RESET\n    FMPM_CUSTOM_USB_RESET();\n#endif\n"
           "#ifdef FMPM_VOICE_EDIT_PACKET\n    usb.sx_on = 0;\n#if FELUCCA_OTA\n    sx_collect = 0;\n#endif\n#endif\n"
           "    midi_usb_end = mi_w;\n    RING_PUBLISH();\n    midi_usb_lost = 1;\n#endif\n}\n"
           "static uint32_t usb_retry_ms;"),
          ("        usb.sx_on = 0;                                 /* channel/system common also ends SysEx */",
           "#ifdef FMPM_CUSTOM_USB_RESET\n"
           "        if (usb.sx_on)\n            FMPM_CUSTOM_USB_RESET();\n"
           "#endif\n"
           "        usb.sx_on = 0;                                 /* channel/system common also ends SysEx */"),
          ("        usb.config = s[2];", "        if (usb.config && s[2] == 0)\n"
           "            midi_usb_session_ended();\n#ifndef FELUCCA_LOADER\n"
           "        if (usb.config != s[2])\n            usb.frame_same = 0;\n#endif\n"
           "        usb.config = s[2];"),
          ("                usb.frame_stalls++;", "                usb.frame_stalls++;\n"
           "                midi_usb_session_ended();"),
          ("        usb.suspends++;\n        usb.suspended = 1;", "        usb.suspends++;\n"
           "        if (usb.config && !usb.suspended)\n            midi_usb_session_ended();\n"
           "        usb.suspended = 1;"),
          ("    if (iu & 0x02u)                                     /* resume */\n        usb.suspended = 0;",
           "    if (iu & 0x02u) {                                   /* resume */\n        usb.suspended = 0;\n"
           "#ifndef FELUCCA_LOADER\n        usb.frame_same = 0;\n#endif\n    }"),
          ("        usb.resets++;\n        sie_index", "        if (usb.config)\n"
           "            midi_usb_session_ended();\n        usb.resets++;\n        sie_index"),
          ("    if (!ep1_take(ep1rx, n))", "#ifndef FELUCCA_LOADER\n"
           "    if (usb.config && !usb.suspended && !ep1_take(ep1rx, n))\n#else\n"
           "    if (!ep1_take(ep1rx, n))\n#endif"))
    patch("bsp/chip/usb_host_desc.h", active_sensing("st"))
    patch("bsp/chip/usb_host.c", ("    mo_r = mo_w;\n    RING_PUBLISH();\n    midi_usb_lost = 1;",
                                    "    mo_r = mo_w;\n    midi_usb_session_ended();"))

    # Leave events in the Bluetooth driver's queue until the audio queue can
    # accept them. The untimed transport queue already has its own policy.
    patch("device/radio.c",
          ("static uint32_t bi_w, bi_r;",
           """static uint32_t bi_w, bi_r;
#if FM1B_BLE_OWN
static uint32_t ble_stale_packets[2];
static volatile uint32_t ble_lost_inputs;

/* Called by the driver with interrupts held. */
static void ble_report_input_loss(unsigned link)
{
    ble_stale_packets[link] = bi_w - bi_r;
    ble_lost_inputs |= link == 0 ? TO_BLE_HOST : TO_BLE_DEV;
}

static void ble_input_advance(void)
{
    bi_r++;
    ble_stale_packets[0] -= ble_stale_packets[0] != 0;
    ble_stale_packets[1] -= ble_stale_packets[1] != 0;
}
#endif"""),
          ("void ble_midi_receive(uint32_t pkt, uint32_t ts)",
           """static int ble_uses_transport_queue(uint32_t pkt)
{
    uint32_t st = pkt >> 8 & 0xffu;
    return st == 0xf8u || st == 0xfau || st == 0xfbu || st == 0xfcu;
}

void ble_midi_receive(uint32_t pkt, uint32_t ts)"""),
          ("    uint32_t st = pkt >> 8 & 0xFFu;\n    if (st == 0xF8u || st == 0xFAu || st == 0xFBu || st == 0xFCu) {",
           "    if (ble_uses_transport_queue(pkt)) {"),
          ("    uint32_t p;\n    if (bt_r != bt_w",
           """    uint32_t p;
#if FM1B_BLE_OWN
    while (ble_stale_packets[0] || ble_stale_packets[1]) {
        unsigned link = (ble_in_q[bi_r % BQ] & 0x10u) != 0;
        if (!ble_stale_packets[link])
            break;
        ble_input_advance();
    }
#endif
    if (bt_r != bt_w"""),
          ("        bi_r++;\n    }", """#if FM1B_BLE_OWN
        ble_input_advance();
#else
        bi_r++;
#endif
    }"""))
    patch("device/bt_own.c",
          ("static volatile uint32_t oi_w, oi_r, oi_lost;",
           """static volatile uint32_t oi_w, oi_r, oi_lost;
static volatile uint32_t own_loss_end[2];
static volatile uint8_t own_loss_pending[2];
static uint32_t own_stale_packets[2];"""),
          ("    if (oi_w - oi_r >= IQ) {\n        oi_lost++;",
           """    if (oi_w - oi_r >= IQ) {
        unsigned cin = pkt & 15u;
        if (cin >= 8u && cin <= 14u && own_role) {
            unsigned link = own_role == 2u;
            own_loss_end[link] = oi_w;
            own_loss_pending[link] = 1;
        }
        oi_lost++;"""),
          ("    while (oi_r != oi_w) {                        /* MIDI in, to radio.c's rings (and its clock smoothing) */",
           """    if (own_loss_pending[0] || own_loss_pending[1]) {
        uint32_t flags = irq_save();
        for (unsigned link = 0; link < 2; ++link) {
            if (!own_loss_pending[link])
                continue;
            uint32_t pending = own_loss_end[link] - oi_r;
            own_stale_packets[link] = pending <= IQ ? pending : 0;
            own_loss_pending[link] = 0;
            ble_report_input_loss(link);
        }
        irq_restore(flags);
    }
    while (oi_r != oi_w) {
        uint32_t packet = own_in[oi_r % IQ].pkt;
        unsigned link = (packet & 0x10u) != 0;
        if (own_loss_pending[link])
            break;
        if (!own_stale_packets[link]) {"""),
          ("        ble_midi_receive_at(own_in[oi_r % IQ].pkt, own_in[oi_r % IQ].t24);\n#else\n"
           "        ble_midi_receive(own_in[oi_r % IQ].pkt, own_in[oi_r % IQ].ts);",
           """            if (bi_w - bi_r >= BQ)
                break;
            ble_midi_receive_at(packet, own_in[oi_r % IQ].t24);
#else
            if (bi_w - bi_r >= BQ && !ble_uses_transport_queue(packet))
                break;
            ble_midi_receive(packet, own_in[oi_r % IQ].ts);"""),
          ("#endif\n        RING_PUBLISH();\n        oi_r++;",
           """#endif
        }
        RING_PUBLISH();
        oi_r++;
        own_stale_packets[0] -= own_stale_packets[0] != 0;
        own_stale_packets[1] -= own_stale_packets[1] != 0;"""))

    patch("include/plat.h", ("int plat_usb_lost(void);",
                              "int plat_usb_lost(void);\nint plat_trs_lost(void);\nuint32_t plat_ble_midi_lost(void);"))
    # The audio consumer skips stale packets only from an input that lost
    # MIDI. A later boundary covers any earlier ones in the same stream.
    patch("device/plat_fm1.c",
          ("int plat_midi_in(uint32_t *pkt, int *port)\n{\n    int from;",
           """static uint32_t midi_usb_old_packets, midi_trs_old_packets;

static void midi_input_advance(void)
{
    RING_PUBLISH();
    mi_r++;
    midi_usb_old_packets -= midi_usb_old_packets != 0;
    midi_trs_old_packets -= midi_trs_old_packets != 0;
}

int plat_midi_in(uint32_t *pkt, int *port)
{
    int from;
    while (midi_usb_old_packets || midi_trs_old_packets) {
        uint8_t source = midi_in_source[mi_r % MQ];
        if (!((source == 1u && midi_usb_old_packets) || (source == 2u && midi_trs_old_packets)))
            break;
        midi_input_advance();
    }"""),
          ("        RING_PUBLISH();\n        mi_r++;\n        from =",
           "        midi_input_advance();\n        from ="),
          ("    midi_usb_lost = 0;", "    uint32_t pending = midi_usb_end - mi_r;\n"
           "    midi_usb_old_packets = pending <= MQ ? pending : 0;\n    midi_usb_lost = 0;"),
          ("#ifdef APP_USB_HOST_NAME", """int plat_trs_lost(void)
{
#if FM1B_TRS
    if (!midi_trs_lost)
        return 0;
    uint32_t pending = midi_trs_end - mi_r;
    midi_trs_old_packets = pending <= MQ ? pending : 0;
    midi_trs_lost = 0;
    return 1;
#else
    return 0;
#endif
}
uint32_t plat_ble_midi_lost(void)
{
#if FM1B_BLE_OWN
    uint32_t lost = ble_lost_inputs;
    ble_lost_inputs = 0;
    return lost;
#else
    return 0;
#endif
}
#ifdef APP_USB_HOST_NAME"""))

    # Use the platform's existing render timing and log transport. Reset only
    # the peak, and take the snapshot atomically against the audio ISR.
    patch("device/main_fm1.c",
          ("#define DS_REQUEST(p, n) 0\n#endif\n#if FM1B_BLE\nstatic char *log_dec(",
           "#define DS_REQUEST(p, n) 0\n#endif\n\nstatic char *log_dec("),
          ("    return b;\n}\n#endif\n\n/* a readout for development over USB-MIDI:",
           "    return b;\n}\n\n/* a readout for development over USB-MIDI:"),
          ("static int log_frame(const uint8_t *p, uint32_t n)\n",
           """static void log_audio_timing(char *line)
{
    uint32_t flags = irq_save();
    uint32_t peak_us = fm1b_dbg.max_us;
    uint32_t xruns = audio_xruns;
    fm1b_dbg.max_us = 0;
    irq_restore(flags);
    memcpy(line, "audio peak-us ", 14);
    char *end = log_dec(line + 14, peak_us);
    memcpy(end, " xruns ", 7);
    end = log_dec(end + 7, xruns);
    *end = '\\0';
    log_line_send(line);
    memcpy(line, "audio build ", 12);
    hexs(line + 12, FM1B_BUILD);
    log_line_send(line);
}

static int log_frame(const uint8_t *p, uint32_t n)
"""),
          ("p[2] != 0x47u)\n        return 0;\n    if (fm1_crash.magic",
           "p[2] != 0x47u)\n        return 0;\n    log_audio_timing(b);\n    if (fm1_crash.magic"))

    toolchain = source / ".toolchain"
    if toolchain.is_dir():
        (destination / ".toolchain").symlink_to(toolchain, target_is_directory=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("fm1_base", type=Path, help="Local fm1-base checkout")
    parser.add_argument("research", type=Path, help="Local VL70-m reverse project")
    parser.add_argument("--host", action="store_true", help="Build the panel simulator")
    parser.add_argument("--usb-test-full-level", action="store_true",
                        help="Keep USB capture at full level with MASTER at zero for silent hardware tests")
    parser.add_argument("--experimental-tone-optimisations", action="store_true",
                        help="Enable the candidate tone renderer layout and exact arithmetic shortcuts")
    precision = parser.add_mutually_exclusive_group()
    precision.add_argument("--experimental-fast", action="store_true",
                           help="Build the single-precision DSP prototype and use fm1-base's BLE stack")
    precision.add_argument("--experimental-compensated", action="store_true",
                           help="Build the DSP prototype with compensated arithmetic in the instrument core")
    parser.add_argument("--reverb-bank", type=Path, help="Enable the experimental factory reverb mix with this captured bank")
    parser.add_argument("--packed-reverb", action="store_true", help="Store only the live reverb delay histories")
    parser.add_argument("--eq-bank", type=Path, help="Enable experimental factory 3-band EQ with this insert capture")
    parser.add_argument("--experimental-software-drive", action="store_true",
                        help="Audition the factory drive inserts with the archived software clipping shape")
    parser.add_argument("--experimental-software-amp", action="store_true",
                        help="Audition the factory Amp Simulator with the archived software clipping shape")
    parser.add_argument("--delay-bank", type=Path, help="Enable experimental factory Delay L/R with this capture")
    parser.add_argument("--experimental-delay-lcr-bank", type=Path,
                        help="Include a Delay L/C/R candidate using this native capture")
    parser.add_argument("--experimental-cross-delay-bank", type=Path,
                        help="Include Cross Delay using the native Echo/Cross Delay capture and archived software taps")
    parser.add_argument("--experimental-echo-bank", type=Path,
                        help="Include Echo using the native Echo/Cross Delay capture and archived software taps")
    parser.add_argument("--compact-reverb-records", action="store_true",
                        help="Store reverb captures in lossless dictionaries and expand them at patch recall")
    parser.add_argument("--experimental-pitch-change", action="store_true",
                        help="Enable the C Pitch Change candidate using the factory H8 settings")
    parser.add_argument("--experimental-aural-exciter", action="store_true",
                        help="Enable the Aural Exciter candidate for all five factory inserts")
    parser.add_argument("--experimental-compressor", action="store_true",
                        help="Enable the Compressor candidate for all three factory inserts")
    parser.add_argument("--experimental-compressor-system", action="store_true",
                        help="Enable Thin Gtr's post-EQ Compressor system return")
    parser.add_argument("--experimental-rotary-speaker", action="store_true",
                        help="Enable Rotary Speaker for all three factory inserts")
    parser.add_argument("--experimental-early-ref1", action="store_true",
                        help="Include the Early Ref 1 inserts on MokoPipe and AlbaPipe")
    parser.add_argument("--experimental-early-ref2", action="store_true",
                        help="Include Early Ref 2 using the local Yamaha software and H8 mixer")
    parser.add_argument("--experimental-touch-wah", action="store_true",
                        help="Enable SynHarmo's factory Touch Wah+Dist insert")
    parser.add_argument("--experimental-touch-wah-system", action="store_true",
                        help="Enable FunkyGtr's post-Overdrive Touch Wah system return")
    parser.add_argument("--experimental-tremolo", action="store_true",
                        help="Enable AnaWurl's factory Tremolo insert")
    parser.add_argument("--experimental-reverse-gate", action="store_true",
                        help="Include the three factory Reverse Gate inserts")
    parser.add_argument("--experimental-gate-reverb", action="store_true",
                        help="Include Claribo's factory Gate Reverb insert")
    parser.add_argument("--experimental-room3", action="store_true",
                        help="Include WackSax's Room 3 Variation system effect")
    parser.add_argument("--experimental-modulation-engine", type=Path, metavar="ENGINE",
                        help="Enable factory Chorus, Celeste, Flanger and Phaser using the local Yamaha software engine")
    parser.add_argument("--experimental-symphonic", action="store_true",
                        help="Include the archived software Symphonic in the modulation build")
    parser.add_argument("--experimental-variation-symphonic", action="store_true",
                        help="Include the four factory Symphonic inserts in the Variation block")
    parser.add_argument("--demo-playback", action="store_true", help="Embed the ten VL70-m ROM demos and their voices")
    parser.add_argument("--experimental-bluetooth-audio", action="store_true",
                        help="Enable Bluetooth audio output (A2DP) in the complete dual-core demo build")
    parser.add_argument("--experimental-custom-effects", action="store_true",
                        help="Use factory and ROM demo effect profiles for imported voices and native effect edits")
    parser.add_argument("--no-ble", action="store_true", help="Disable Bluetooth")
    parser.add_argument("--experimental-key-velocity", action="store_true",
                        help="Read onboard-key velocity and enable VL70-m Velocity breath for those keys")
    parser.add_argument("--single-core-render", action="store_true",
                        help="Use the original audio buffering and panel scan instead of the dual-core renderer")
    parser.add_argument("--experimental-small-patch-groups", action="store_true",
                        help="Pack four voices per factory block to reduce cache-miss decode time")
    parser.add_argument("--sdk", type=Path, help="JieLi AC79 SDK checkout")
    parser.add_argument("--lz4-library", help="Path to liblz4 if it is outside the system library search")
    args = parser.parse_args()
    if args.experimental_pitch_change and not args.delay_bank:
        parser.error("--experimental-pitch-change requires --delay-bank")
    if args.experimental_aural_exciter and not (args.delay_bank and args.experimental_modulation_engine):
        parser.error("--experimental-aural-exciter requires --delay-bank and --experimental-modulation-engine")
    if args.experimental_compressor and not args.delay_bank:
        parser.error("--experimental-compressor requires --delay-bank")
    if args.experimental_compressor_system and not (args.experimental_compressor and args.eq_bank):
        parser.error("--experimental-compressor-system requires --experimental-compressor and --eq-bank")
    if args.experimental_rotary_speaker and not (args.delay_bank and args.experimental_modulation_engine):
        parser.error("--experimental-rotary-speaker requires --delay-bank and --experimental-modulation-engine")
    if args.compact_reverb_records and not args.reverb_bank:
        parser.error("--compact-reverb-records requires --reverb-bank")
    if args.experimental_early_ref1 and not (args.delay_bank and args.experimental_modulation_engine):
        parser.error("--experimental-early-ref1 requires --delay-bank and --experimental-modulation-engine")
    if args.experimental_early_ref2 and not (args.delay_bank and args.experimental_modulation_engine):
        parser.error("--experimental-early-ref2 requires --delay-bank and --experimental-modulation-engine")
    if args.experimental_touch_wah and not (args.delay_bank and args.experimental_modulation_engine):
        parser.error("--experimental-touch-wah requires --delay-bank and --experimental-modulation-engine")
    if args.experimental_touch_wah_system and not (args.experimental_touch_wah and args.experimental_software_drive):
        parser.error("--experimental-touch-wah-system requires --experimental-touch-wah and --experimental-software-drive")
    if args.experimental_tremolo and not (args.delay_bank and args.experimental_modulation_engine):
        parser.error("--experimental-tremolo requires --delay-bank and --experimental-modulation-engine")
    if args.experimental_reverse_gate and not (args.delay_bank and args.experimental_modulation_engine):
        parser.error("--experimental-reverse-gate requires --delay-bank and --experimental-modulation-engine")
    if args.experimental_gate_reverb and not (args.delay_bank and args.experimental_modulation_engine):
        parser.error("--experimental-gate-reverb requires --delay-bank and --experimental-modulation-engine")
    if args.experimental_room3 and not (args.delay_bank and args.experimental_modulation_engine):
        parser.error("--experimental-room3 requires --delay-bank and --experimental-modulation-engine")
    if args.experimental_cross_delay_bank and not (args.delay_bank and args.experimental_modulation_engine):
        parser.error("--experimental-cross-delay-bank requires --delay-bank and --experimental-modulation-engine")
    if args.experimental_echo_bank and not (args.delay_bank and args.experimental_modulation_engine):
        parser.error("--experimental-echo-bank requires --delay-bank and --experimental-modulation-engine")
    if args.experimental_symphonic and not args.experimental_modulation_engine:
        parser.error("--experimental-symphonic requires --experimental-modulation-engine")
    if args.experimental_variation_symphonic and not args.experimental_symphonic:
        parser.error("--experimental-variation-symphonic requires --experimental-symphonic")
    if args.demo_playback and not args.experimental_custom_effects:
        parser.error("--demo-playback requires --experimental-custom-effects for the recorded demo voices")
    if args.experimental_custom_effects and not (args.packed_reverb and args.delay_bank and args.eq_bank and
                                                 args.experimental_modulation_engine):
        parser.error("--experimental-custom-effects needs the packed reverb, EQ, delay and modulation assets")
    if args.experimental_modulation_engine and not args.reverb_bank:
        parser.error("--experimental-modulation-engine requires --reverb-bank")
    if args.packed_reverb and not args.reverb_bank:
        parser.error("--packed-reverb requires --reverb-bank")
    if args.delay_bank and not args.packed_reverb:
        parser.error("--delay-bank requires --packed-reverb to fit the two delay histories")
    if args.experimental_delay_lcr_bank and not args.delay_bank:
        parser.error("--experimental-delay-lcr-bank requires --delay-bank")
    if args.experimental_software_drive and not (args.eq_bank and args.reverb_bank):
        parser.error("--experimental-software-drive requires --eq-bank and --reverb-bank")
    if args.experimental_software_amp and not (args.eq_bank and args.reverb_bank):
        parser.error("--experimental-software-amp requires --eq-bank and --reverb-bank")
    library = args.lz4_library or ctypes.util.find_library("lz4")
    if not library:
        parser.error("liblz4 was not found. Pass its path with --lz4-library.")

    project = Path(__file__).resolve().parent.parent
    experimental = args.experimental_fast or args.experimental_compensated
    parallel_render = (args.experimental_compensated and not args.single_core_render
                       and not args.experimental_key_velocity
                       and bool(args.experimental_cross_delay_bank or args.experimental_echo_bank))
    if args.experimental_bluetooth_audio and (not (args.demo_playback and parallel_render) or args.no_ble):
        parser.error("--experimental-bluetooth-audio needs the dual-core demo build with Bluetooth enabled")
    if args.experimental_tone_optimisations and not parallel_render:
        parser.error("--experimental-tone-optimisations needs the compensated dual-core renderer")
    variant = "fm1"
    if args.experimental_fast:
        variant = "fm1-fast"
    elif args.experimental_compensated:
        variant = "fm1-compensated"
    if args.reverb_bank:
        variant += "-reverb"
    if args.packed_reverb:
        variant += "-packed"
    if args.eq_bank:
        variant += "-eq"
    if args.delay_bank:
        variant += "-delay"
    if args.experimental_delay_lcr_bank:
        variant += "-lcr"
    if args.experimental_software_drive:
        variant += "-software-drive"
    if args.experimental_software_amp:
        variant += "-software-amp"
    if args.experimental_modulation_engine:
        variant += "-modulation"
    if args.experimental_custom_effects:
        variant += "-custom-fx"
    if args.experimental_symphonic:
        variant += "-symphonic"
    if args.experimental_cross_delay_bank:
        variant += "-cross-delay"
    if args.experimental_early_ref1:
        variant += "-early-ref1"
    if args.experimental_early_ref2:
        variant += "-early-ref2"
    if args.experimental_echo_bank:
        variant += "-echo"
    if args.compact_reverb_records:
        variant += "-compact-reverb-records"
    if args.experimental_pitch_change:
        variant += "-pitch-change"
    if args.experimental_aural_exciter:
        variant += "-aural-exciter"
    if args.experimental_variation_symphonic:
        variant += "-variation-symphonic"
    if args.experimental_compressor:
        variant += "-compressor"
    if args.experimental_compressor_system:
        variant += "-compressor-system"
    if args.experimental_rotary_speaker:
        variant += "-rotary"
    if args.experimental_reverse_gate:
        variant += "-reverse-gate"
    if args.experimental_gate_reverb:
        variant += "-gate-reverb"
    if args.experimental_room3:
        variant += "-room3"
    if args.experimental_touch_wah:
        variant += "-touch-wah"
    if args.experimental_touch_wah_system:
        variant += "-touch-wah-system"
    if args.experimental_tremolo:
        variant += "-tremolo"
    if args.experimental_key_velocity:
        variant += "-key-velocity"
    if args.experimental_small_patch_groups:
        variant += "-patch4"
    if parallel_render:
        variant += "-dual-core"
    if args.demo_playback:
        variant += "-demos"
    if args.experimental_bluetooth_audio:
        variant += "-a2dp"
    if args.experimental_tone_optimisations:
        variant += "-tone-test"
    if args.usb_test_full_level:
        variant += "-usb-test"
    if len(variant) > 255:
        # Keep existing variant paths while fitting filesystems with a 255-byte component limit.
        variant = variant[:200].rstrip("-") + "-" + hashlib.sha256(variant.encode("ascii")).hexdigest()[:16]
    layout = project / "build" / variant
    engine = args.research / "analysis" / "standalone" / "vl_zig"
    platform = args.fm1_base.resolve()
    builder = platform / "tools" / "build.py"
    if not builder.is_file():
        parser.error(f"Could not find fm1-base builder at {builder}")
    layout.mkdir(parents=True, exist_ok=True)
    for name in ("app.c", "panel_lcd.inc", "home_lcd.inc", "home_lcd_font.inc", "home_lcd_font-LICENSE.txt",
                 "effect_resolver.inc", "delay_parameters.inc", "voice_editor.inc",
                 "controller.h", "controller.inc", "controller_sysex.inc", "controller_menu.inc", "internal_store.inc", "internal_midi.inc"):
        shutil.copyfile(project / "fm1" / name, layout / name)
    app_header = (project / "fm1" / "app.h").read_text()
    if parallel_render:
        app_header = "#define FMPM_RENDER_PIPELINE 1\n" + app_header
    if args.reverb_bank:
        app_header = "#define FMPM_FACTORY_REVERB 1\n" + app_header
    if args.compact_reverb_records:
        app_header = "#define FMPM_COMPACT_REVERB_RECORDS 1\n" + app_header
    if args.packed_reverb:
        app_header = "#define FMPM_REVERB_PACKED 1\n" + app_header
    if args.eq_bank:
        app_header = "#define FMPM_FACTORY_EQ 1\n" + app_header
    if args.delay_bank:
        app_header = "#define FMPM_FACTORY_DELAY 1\n#define FMPM_SHARED_EFFECT_HISTORY 1\n" + app_header
    if args.experimental_delay_lcr_bank:
        app_header = "#define FMPM_FACTORY_DELAY_LCR 1\n" + app_header
    if args.experimental_software_drive:
        app_header = "#define FMPM_FACTORY_SOFTWARE_DRIVE 1\n" + app_header
    if args.experimental_software_amp:
        app_header = "#define FMPM_FACTORY_SOFTWARE_AMP 1\n" + app_header
    if args.experimental_modulation_engine:
        app_header = "#define FMPM_FACTORY_MODULATION 1\n" + app_header
    if args.experimental_symphonic:
        app_header = "#define FMPM_FACTORY_SYMPHONIC 1\n" + app_header
    if args.experimental_variation_symphonic:
        app_header = "#define FMPM_FACTORY_VARIATION_SYMPHONIC 1\n" + app_header
    stereo_banks = {kind: bank for kind, bank in ((CROSS_DELAY, args.experimental_cross_delay_bank),
                                                  (ECHO, args.experimental_echo_bank)) if bank}
    if stereo_banks:
        app_header = "#define FMPM_FACTORY_STEREO_DELAY 1\n" + app_header
    if args.experimental_echo_bank:
        app_header = "#define FMPM_FACTORY_ECHO 1\n" + app_header
    reflection_effects = (args.experimental_early_ref1 or args.experimental_early_ref2 or
                          args.experimental_gate_reverb or args.experimental_reverse_gate)
    if reflection_effects:
        app_header = "#define FMPM_FACTORY_EARLY_REF 1\n" + app_header
    if args.experimental_reverse_gate or args.experimental_gate_reverb:
        app_header = "#define FMPM_FACTORY_REFLECTION_RETURN 1\n" + app_header
    if args.experimental_touch_wah:
        app_header = "#define FMPM_FACTORY_TOUCH_WAH 1\n" + app_header
    if args.experimental_touch_wah_system:
        app_header = "#define FMPM_FACTORY_TOUCH_WAH_SYSTEM 1\n" + app_header
    if args.experimental_tremolo:
        app_header = "#define FMPM_FACTORY_TREMOLO 1\n" + app_header
    if args.experimental_room3:
        app_header = "#define FMPM_FACTORY_ROOM3 1\n" + app_header
    if args.experimental_pitch_change:
        app_header = "#define FMPM_FACTORY_PITCH_CHANGE 1\n" + app_header
    if args.experimental_aural_exciter:
        app_header = "#define FMPM_FACTORY_AURAL_EXCITER 1\n" + app_header
    if args.experimental_compressor:
        app_header = "#define FMPM_FACTORY_COMPRESSOR 1\n" + app_header
    if args.experimental_compressor_system:
        app_header = "#define FMPM_FACTORY_COMPRESSOR_SYSTEM 1\n" + app_header
    if args.experimental_rotary_speaker:
        app_header = "#define FMPM_FACTORY_ROTARY 1\n" + app_header
    if args.experimental_custom_effects:
        app_header = "#define FMPM_CUSTOM_EFFECTS 1\n" + app_header
    if args.experimental_key_velocity:
        app_header = "#define APP_TOUCH\n" + app_header
    if args.demo_playback:
        app_header = "#define FMPM_DEMO_PLAYBACK 1\n" + app_header
    if args.experimental_tone_optimisations:
        app_header = "#define FMPM_TONE_OPTIMISATIONS 1\n" + app_header
    if args.usb_test_full_level:
        app_header = "#define FMPM_USB_TEST_FULL_LEVEL 1\n" + app_header
    (layout / "app.h").write_text(app_header)
    config = (project / "fm1" / "fm1.toml").read_text()
    if args.reverb_bank or args.eq_bank:
        # Leave room for the labelled voice editor below the Custom store at 0xC0000.
        config += 'app_end = 0xB1000\n'
    elif args.demo_playback:
        config += 'app_end = 0xA8000\n'
    if args.experimental_bluetooth_audio:
        # Rebalance unused CPU0 main stack space and keep the 8 KiB SRAM reserve.
        # Pack boot sections and font bitmaps to keep the existing flash layout.
        config += ('bt_audio = true\nbt_audio_sim = true\nbt_audio_jobs = true\nmain_stack = 9728\n'
                   'boot_pack = true\nfont_pack = true\ncrash_history = true\n')
    if stereo_banks:
        config += 'ram_layout = "packed"\n'
    flags = ['"-DFMPM_FM1"']
    if args.packed_reverb:
        flags.append('"-DFMPM_REVERB_PACKED"')
    if args.delay_bank:
        flags.append('"-DFMPM_SHARED_EFFECT_HISTORY"')
    if experimental:
        flags.extend(['"-DFMPM_EXPERIMENTAL_DSP"', '"-DFMPM_PRESSURE_TABLE"'])
        config += 'ble_stack = "own"\n'
    if args.experimental_modulation_engine:
        flags.append('"-DFMPM_PHASER_FLOAT"')
    if args.experimental_symphonic:
        flags.append('"-DFMPM_SYMPHONIC_COMPACT_ONLY"')
    if args.experimental_compensated:
        flags.append('"-DFMPM_COMPENSATED_DSP"')
    if parallel_render:
        flags.append('"-DFMPM_RENDER_PIPELINE"')
        config += ('cpu2 = true\naudio_ahead = true\ncache_ram_ways = 7\n'
                   'input_hz = 2000\no3 = ["core/dsp.c"]\n')
    if args.experimental_tone_optimisations:
        flags.append('"-DFMPM_TONE_OPTIMISATIONS=1"')
    config += "o2_cflags = [" + ", ".join(flags) + "]\n"
    # Separate C units for fm1-base's device and host builds.
    shutil.copytree(project / "firmware", layout / "core", dirs_exist_ok=True)
    group_size = 4 if args.experimental_small_patch_groups else PATCHES_PER_BLOCK
    if args.experimental_small_patch_groups:
        # The platform unity build and the separate C units must share the cache layout.
        header = layout / "core" / "patch_bank.h"
        header.write_text(f"#define FMPM_PATCH_GROUP_COUNT {group_size}\n" + header.read_text())
    try:
        if experimental:
            generate_pressure_table(project, layout, args.research)
        rom = (args.research / "vl70m_swapped.bin").read_bytes()
        write_internal_asset(layout / "internal_assets.inc", rom)
        demos = DemoEffects.read(args.research, rom) if args.experimental_custom_effects else None
        if args.demo_playback:
            write_demo_assets(layout / "demo_assets.inc", args.research, rom)
        # The Yamaha MIDI handler indexes 33 consecutive 128-byte curves.
        breath_curves = rom[0x49FC7:0x4B047]
        wx_expand = rom[0x49E47:0x49EC7]
        if len(wx_expand) != 128 or wx_expand[0] != 0 or wx_expand[64] != 64 or wx_expand[127] != 127:
            raise ValueError("Unexpected Yamaha WX Expand curve")
        left_pan = rom[0xC6570:0xC65F0]
        right_pan = rom[0xC65F0:0xC6670]
        if left_pan[1:] != right_pan[:0:-1] or left_pan[64] != 8:
            raise ValueError("Unexpected Yamaha pan tables")
        initial = (engine / "synthesis_data.bin").read_bytes()
        if args.experimental_compensated:
            check_smoother_layout(initial)
        if args.experimental_tone_optimisations:
            write_dsp_constants(layout / "core" / "generated_dsp_constants.inc",
                                project / "firmware" / "dsp" / "locations.h", initial)
        write_assets(layout / "factory_assets.inc", pack(rom, library, group_size=group_size), synth_tables(rom),
                     initial, (engine / "post_data.bin").read_bytes(),
                     breath_curves, wx_expand, left_pan, rom[0xC6470:0xC64F0], xg_voices(rom),
                     engine / "effects" / "send_gains.bin")
        if args.reverb_bank:
            write_reverb_assets(layout / "reverb_assets.inc", args.reverb_bank, args.packed_reverb, rom, demos,
                                compact=args.compact_reverb_records,
                                post_mono_send=args.experimental_touch_wah_system or args.experimental_compressor_system)
        if args.eq_bank:
            write_eq_assets(layout / "eq_assets.inc", args.eq_bank, rom)
        if args.experimental_software_drive:
            write_drive_assets(layout / "drive_assets.inc", args.eq_bank, rom,
                               engine / "effects" / "demo_configurations.bin", demos)
        if args.experimental_software_amp:
            write_amp_assets(layout / "amp_assets.inc", args.eq_bank, rom,
                             engine / "effects" / "demo_configurations.bin", demos)
        if args.delay_bank:
            stereo_delay = ((stereo_banks, args.research.resolve(), args.experimental_modulation_engine)
                            if stereo_banks else None)
            early_ref = ((args.research.resolve(), args.experimental_modulation_engine, args.experimental_early_ref1,
                          args.experimental_early_ref2, args.experimental_gate_reverb, args.experimental_reverse_gate)
                         if reflection_effects else None)
            write_delay_assets(layout / "delay_assets.inc", args.delay_bank, args.reverb_bank, rom,
                               args.experimental_delay_lcr_bank, bool(args.experimental_modulation_engine), demos,
                               stereo_delay=stereo_delay, early_ref=early_ref,
                               pitch_change=args.research.resolve() if args.experimental_pitch_change else None,
                               exciter=args.research.resolve() if args.experimental_aural_exciter else None,
                               compressor=(args.research.resolve(), args.experimental_compressor_system)
                               if args.experimental_compressor else None,
                               rotary=(args.research.resolve(), args.experimental_modulation_engine)
                               if args.experimental_rotary_speaker else None,
                               touch_wah=(args.research.resolve(), args.experimental_touch_wah_system)
                               if args.experimental_touch_wah else None,
                               tremolo=(args.research.resolve(), args.experimental_modulation_engine)
                               if args.experimental_tremolo else None,
                               room3=(args.research.resolve(), args.experimental_modulation_engine)
                               if args.experimental_room3 else None)
        if args.experimental_modulation_engine:
            write_modulation_assets(layout / "modulation_assets.inc", rom, args.research.resolve(),
                                    args.experimental_modulation_engine, demos, symphonic=args.experimental_symphonic,
                                    variation_symphonic=args.experimental_variation_symphonic)
        if args.reverb_bank or args.eq_bank:
            available = {name for name, enabled in (
                ("reverb", args.reverb_bank), ("eq", args.eq_bank), ("delay", args.delay_bank),
                ("drive", args.experimental_software_drive), ("amp", args.experimental_software_amp),
                ("modulation", args.experimental_modulation_engine),
            ) if enabled}
            write_effect_profiles(layout, (effects for _, effects in patch_settings(rom)), available)
    except (KeyError, OSError, RuntimeError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")

    # fm1-base does not include .inc files in its diagnostic build ID.
    # Hash generated assets, DSP includes and the HOME font into the staged config.
    digest = hashlib.sha256()
    includes = sorted((layout / "core").rglob("*.inc"))
    includes.extend(layout / name for name in ("home_lcd.inc", "home_lcd_font.inc"))
    assets = [layout / "factory_assets.inc"]
    if args.reverb_bank:
        assets.append(layout / "reverb_assets.inc")
    if args.eq_bank:
        assets.append(layout / "eq_assets.inc")
    if args.experimental_software_drive:
        assets.append(layout / "drive_assets.inc")
    if args.experimental_software_amp:
        assets.append(layout / "amp_assets.inc")
    if args.delay_bank:
        assets.append(layout / "delay_assets.inc")
    if args.experimental_modulation_engine:
        assets.append(layout / "modulation_assets.inc")
    if args.demo_playback:
        assets.append(layout / "demo_assets.inc")
    if args.reverb_bank or args.eq_bank:
        assets.append(layout / "effect_profiles.inc")
    for source in [*assets, *includes]:
        digest.update(str(source.relative_to(layout)).encode() + b"\0")
        digest.update(source.read_bytes() + b"\0")
    (layout / "fm1.toml").write_text(config + f"# DSP and factory asset SHA-256 {digest.hexdigest()}\n")

    # fm1-base's word generator requires a URL. The development app uses the
    # reader's built-in pronunciations and publishes no custom dictionary.
    (layout / "words.tsv").write_text("# url: https://localhost/words/\n", encoding="ascii")
    command = [sys.executable, str(builder), str(layout)]
    if args.host:
        command.append("--host")
    if args.no_ble:
        command.append("--no-ble")
    env = os.environ.copy()
    if args.sdk:
        env["AC79_SDK"] = str(args.sdk.resolve())
    with tempfile.TemporaryDirectory(prefix="fm1-platform-", dir=layout.parent) as staged:
        try:
            staged_platform = Path(staged)
            stage_platform(platform, staged_platform, bluetooth_audio=args.experimental_bluetooth_audio,
                           demo_playback=args.demo_playback)
            if args.experimental_bluetooth_audio:
                # fm1-base's build ID omits the vendor Bluetooth source tree.
                digest = hashlib.sha256()
                for name in ("bt/br/sbc/sbc_dct.h", "bt/br/uECC.c"):
                    digest.update((staged_platform / name).read_bytes())
                with (layout / "fm1.toml").open("a") as output:
                    output.write(f"# Bluetooth audio platform SHA-256 {digest.hexdigest()}\n")
        except (OSError, ValueError) as error:
            parser.exit(1, f"{error}\n")
        command[1] = str(Path(staged) / "tools" / "build.py")
        return subprocess.run(command, env=env).returncode


if __name__ == "__main__":
    sys.exit(main())

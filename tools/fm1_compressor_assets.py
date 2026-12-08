"""Capture Yamaha's Compressor setup and verify Thin Gtr's system feed."""

import math

from capture_factory_delay import factory_route
from capture_factory_inserts import POST_MONO_SEND_PAD
from capture_factory_modulation import live_mixer, send_cc
from capture_factory_reverb import capture_class
from check_nrpn import PART, execute


COMPRESSOR = 83
ATTACK_MS = tuple(range(1, 11)) + (12, 14, 16, 18, 20, 23, 26, 30, 35, 40)
MEG_RATIOS = {2: 0, 4: 1, 6: 2}


def trace_thin_gtr(cpu, part, effects, rom):
    if (effects[80:82] != b"\x4c\0" or effects[92] != 0 or part[20] != 127 or
            cpu.read(0x20A157, 1) != 1):
        raise ValueError("Thin Gtr did not select the post-EQ mono mixer")
    result = {}
    for value in range(128):
        code = min(255, rom[0xC64F0 + value] + POST_MONO_SEND_PAD)
        send_cc(cpu, 94, value)
        writes = cpu.writes
        if (cpu.read(PART + 20, 1) != value or
                any(writes[9, i] != code for i in (0x1D, 0x2D)) or
                any(writes[9, i] != 255 for i in (0x10, 0x11, 0x3A, 0x3B, 0x0A, 0x0B)) or
                any(writes[9, i] != 24 for i in (0x4A, 0x5B))):
            raise ValueError(f"Unexpected Thin Gtr Compressor route at CC94 {value}")
        result[value] = code
    for pan, downstream in ((1, (22, 255)), (127, (255, 22))):
        send_cc(cpu, 10, pan)
        if (tuple(cpu.writes[9, i] for i in (0x4D, 0x5D)) != downstream or
                tuple(cpu.writes[9, i] for i in (0x1D, 0x2D)) != (POST_MONO_SEND_PAD,) * 2):
            raise ValueError("Thin Gtr's Compressor send changed with part pan")
    return result


def load_compressor(settings, rom, research, *, system=False):
    analysis = research / "analysis"
    capture = capture_class(analysis)
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    records, configurations, system_trace = {}, [], None
    for index, (part, effects) in enumerate(settings):
        if effects[41:43] != bytes((COMPRESSOR, 0)):
            continue
        cpu = live_mixer(capture, rom, ram, part, effects)
        execute(cpu, 0x5090)
        execute(cpu, 0x536E)
        if cpu.read(0x20A8AB, 1) != 29:
            raise ValueError("Unexpected native Compressor selector")
        route = factory_route(effects, COMPRESSOR)
        thin_gtr = route == "system" and index == 78
        if thin_gtr:
            system_trace = trace_thin_gtr(cpu, part, effects, rom)
            if not system:
                continue
        elif route != "insert":
            raise ValueError(f"Unexpected Compressor assignment at factory index {index}")
        attack, release, threshold, ratio, makeup = effects[44:53:2]
        words = cpu.writes
        attack_step, release_keep = words[12, 0x52], words[12, 0x66]
        threshold_word, output_word = words[12, 0x39], words[12, 0x63]
        expected_attack = round(32768 * -math.expm1(-1 / (44.1 * ATTACK_MS[attack])))
        expected_release = int(32768 * math.exp(-1 / (441 * (release + 1))))
        expected_threshold = min(32767, int(65536 * 2 ** ((73 - threshold) / 6)))
        expected_output = min(16383, int(16384 * (makeup / 127) ** 2))
        if (attack_step + words[12, 0x51] != 32768 or attack_step != words[12, 0x53] or
                abs(attack_step - expected_attack) > 1 or release_keep != expected_release or
                threshold_word != expected_threshold or output_word != expected_output or
                not any(words[12, slot] for slot in (0x44, 0x45, 0x46, 0x4C, 0x4D, 0x4E))):
            raise ValueError(f"Unexpected native Compressor control words on factory index {index}")
        if not 0 < threshold_word < 8192:
            raise ValueError("Compressor threshold exceeds the generated knee intervals")
        # The MU2000 rounds maximum makeup to unity. Each source sample is
        # divided by four on entry and the level-matched return is doubled.
        return_word = 16384 if makeup == 127 else output_word
        controls = (attack_step / 65536, threshold_word / 32768, return_word / 8192)
        configurations.append((controls, MEG_RATIOS[ratio]))

        addresses = {"dry": (0x72, 0x73), "wet": (0x7A, 0x7B), "return": (0x4A, 0x5B),
                     "to_reverb": (0x3A, 0x3B), "to_chorus": (0x0A, 0x0B)}
        mix = {name: [words[9, slot] for slot in slots] for name, slots in addresses.items()}
        wet = 0 if thin_gtr else 16
        if (mix["dry"] != [255, 255] or mix["wet"] != [wet, wet] or
                (thin_gtr and mix["return"] != [24, 24]) or
                mix["to_reverb"] != [255, 255] or mix["to_chorus"] != [255, 255]):
            raise ValueError(f"Unexpected Compressor mixer routing on factory index {index}")
        records[index] = {"compressor": len(configurations), "routing": route, "mix_codes": mix,
                          "variation_settings": list(effects[41:80])}
    if len(records) != 3 + system or system_trace is None:
        raise ValueError("Expected three factory Compressor inserts and Thin Gtr's system assignment")
    print("Staged three Compressor inserts. Verified Thin Gtr's post-EQ CC94 slots 1D and 2D "
          f"at levels 0, 1, 64 and 127: {[system_trace[i] for i in (0, 1, 64, 127)]}.", flush=True)
    if system:
        print("Staged Thin Gtr's Compressor system return and checked all 128 CC94 positions.", flush=True)
    return records, configurations


def write_compressor(output, configurations):
    output.write("static const struct fmpm_compressor_config factory_compressor[] = {\n")
    sensitivity = (0x1C48 * 32 / 32768).hex()
    release = (0x7FC0 / 32768).hex()
    for controls, ratio in configurations:
        attack, threshold, output_gain = (f"{v.hex()}f" for v in controls)
        output.write(f"    {{{{{sensitivity}f, {threshold}, {attack}, {release}f, {ratio}}}, "
                     f"{output_gain}}},\n")
    output.write("};\n")

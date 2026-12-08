"""Stage the five Aural Exciter inserts from original H8 controller uploads."""

import cmath
import math
from struct import unpack_from

from capture_factory_delay import factory_route
from capture_factory_modulation import live_mixer
from capture_factory_reverb import capture_class
from check_nrpn import execute
from fm1_modulation_assets import floats


AURAL_EXCITER = 81
# Input high-pass coefficients at MEG 0x126, 0x124 and 0x125 from the
# corrected stock MU2000 captures, indexed by the saved HPF cutoff.
MU2000_INPUT_FILTER = {
    45: (0x2C57, 0x5295, -0x1EC7),
    46: (0x2A8C, 0x4DCA, -0x1C64),
    48: (0x2653, 0x420A, -0x1743),
}


def check_filters(rom, cutoff, input_b, input_a, output_b, output_a):
    tangent, = unpack_from(">f", rom, 0xC5D98 + 4 * cutoff)
    corner = cmath.exp(-2j * math.atan(tangent))
    a1, a2 = input_a
    root = cmath.sqrt(a1 * a1 + 4 * a2)
    if max(abs((a1 + root) / 2), abs((a1 - root) / 2), abs(output_a)) >= 1:
        raise ValueError("Unstable Aural Exciter high-pass filter")
    for z, target in ((1, 0), (corner, math.sqrt(0.5)), (-1, 1)):
        first = abs(sum(b * z**i for i, b in enumerate(input_b)) / (1 - a1 * z - a2 * z**2))
        second = abs((output_b[0] + output_b[1] * z) / (1 - output_a * z))
        if max(abs(first - target), abs(second - target)) > 0.001:
            raise ValueError(f"Aural Exciter filter response differs from cutoff code {cutoff}")


def load_exciter(settings, rom, research):
    analysis = research / "analysis"
    capture = capture_class(analysis)
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    records, configurations = {}, []
    for index, (part, effects) in enumerate(settings):
        if effects[41:43] != bytes((AURAL_EXCITER, 0)) or factory_route(effects, AURAL_EXCITER) is None:
            continue
        if factory_route(effects, AURAL_EXCITER) != "insert":
            raise ValueError("Unexpected factory Aural Exciter system assignment")
        cpu = live_mixer(capture, rom, ram, part, effects)
        execute(cpu, 0x5090)
        execute(cpu, 0x536E)
        if cpu.read(0x20A8AB, 1) != 28:
            raise ValueError("Unexpected native Aural Exciter selector")
        words = cpu.writes

        def q14(slot):
            word = words[12, slot]
            return (word if word < 32768 else word - 65536) / 16384

        input_b = tuple(map(q14, (0x3C, 0x3D, 0x3E)))
        input_a = tuple(map(q14, (0x3B, 0x3A)))
        output_b = tuple(map(q14, (0x60, 0x5F)))
        output_a = q14(0x5E)
        check_filters(rom, effects[44], input_b, input_a, output_b, output_a)
        if words[12, 0x43] != 258 * effects[46] or words[12, 0x65] != 129 * effects[48]:
            raise ValueError("Aural Exciter drive or mix differs from its H8 upload")
        b0, a1, a2 = MU2000_INPUT_FILTER[effects[44]]
        # Fold the two near-unity register transfers into the harmonic mix.
        measured_mix = q14(0x65) * (32767 / 32768) ** 2 / 2
        configurations.append((b0 / 16384, (a1 / 16384, a2 / 16384),
                               output_a, q14(0x43), measured_mix))
        addresses = {"dry": (0x72, 0x73), "wet": (0x7A, 0x7B), "return": (0x4A, 0x5B),
                     "to_reverb": (0x3A, 0x3B), "to_chorus": (0x0A, 0x0B)}
        mix = {name: [words[9, slot] for slot in slots] for name, slots in addresses.items()}
        if mix["dry"] != [255, 255] or mix["wet"] != [16, 16]:
            raise ValueError("Unexpected factory Aural Exciter insert routing")
        records[index] = {"exciter": len(configurations), "routing": "insert", "mix_codes": mix,
                          "variation_settings": list(effects[41:80])}
    if len(records) != 5:
        raise ValueError(f"Expected five factory Aural Exciter inserts, got {len(records)}")
    print("Staged five Aural Exciter profiles with measured high-pass filters, drive, mix and H8 sends.", flush=True)
    return records, configurations


def write_exciter(source, configurations):
    source.write("static const struct fmpm_exciter_config factory_exciter[] = {\n")
    for input_gain, feedback, output_feedback, drive, mix in configurations:
        source.write(f"    {{{input_gain.hex()}f, {floats(feedback)}, "
                     f"{output_feedback.hex()}f, {drive.hex()}f, {mix.hex()}f}},\n")
    source.write("};\n")

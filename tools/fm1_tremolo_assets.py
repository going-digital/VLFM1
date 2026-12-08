"""Recover AnaWurl's factory Tremolo schedule and H8 mixer settings."""

from struct import unpack_from

from capture_factory_delay import factory_route
from capture_factory_modulation import live_mixer
from capture_factory_reverb import capture_class
from check_nrpn import execute
from fm1_modulation_assets import floats, load_software_engine
from native_eq_tables import band_words, table_inputs

TREMOLO = 70
PROGRAM = 24
ENTRY = 0x23110
HISTORY = 65


def configure_tremolo(oracle, effects):
    oracle.controller()
    oracle.control_call(0x28F80, 0, 12)
    params = [128 * hi + lo for hi, lo in zip(effects[43:63:2], effects[44:63:2])] + list(effects[74:80])
    for index, value in enumerate(params):
        oracle.control_call(0x29040, index, 127 if index == 9 else value)
    word = lambda offset: oracle.read32(oracle.state + offset)
    data = bytes(oracle.u.mem_read(word(0x5C), 3072))

    def values(*slots):
        return tuple(unpack_from("<f", data, 16 * slot)[0] for slot in slots)

    # The zero-phase profile has a fixed read at offset 2 + 64, and the
    # most recent write to that address is 65 frames old (store offset 1).
    if (word(0x17C) != 0x10000000 + ENTRY or
            tuple(word(offset) for offset in (0x298, 0x2A8, 0x2B0)) != (0, 0, 0) or
            tuple(word(offset) for offset in (0x104, 0x118, 0x14C, 0x150)) != (2, 2, 1, 0) or
            values(0x74, 0x75, 0x76, 0x84, 0x85, 0x86) != (-.03125, 0, 2048, -.03125, 0, 2048) or
            values(0xAA, 0xAD) != (1, 1)):
        raise ValueError("AnaWurl no longer matches the compact Tremolo tap schedule")

    bias, keep, step, midpoint, depth, output = values(0x6F, 0x71, 0x72, 0x73, 0x83, 0xB4)
    highpass = values(0x7E, 0x7F, 0x80)
    lowpass = values(0xA7, 0xA8, 0xA9)
    if ((bias, keep, step, midpoint, depth, output) != values(0x7A, 0x7B, 0x7C, 0x7D, 0x94, 0xB9) or
            highpass != values(0x98, 0x99, 0x9A) or lowpass != values(0x9B, 0x9C, 0x9D) or
            step != word(0x2A0) * 2.0 ** -22 or keep != 1.0 - step or
            any(abs(taps[2]) >= 1 for taps in (highpass, lowpass))):
        raise ValueError("AnaWurl's Tremolo channels differ or use unsupported coefficients")
    return word(0x2A0), (bias, keep, step, midpoint, depth, output), (highpass, lowpass)


def load_tremolo(settings, rom, research, engine):
    indices = [index for index, (_, effects) in enumerate(settings) if effects[41] == TREMOLO]
    if indices != [PROGRAM]:
        raise ValueError("Expected only AnaWurl's factory Tremolo assignment")
    part, effects = settings[PROGRAM]
    if effects[42] != 0 or factory_route(effects, TREMOLO) != "insert":
        raise ValueError("Expected AnaWurl's Tremolo to be a Variation insert")
    analysis = research / "analysis"
    capture = capture_class(analysis)
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    cpu = live_mixer(capture, rom, ram, part, effects)
    execute(cpu, 0x5090)
    execute(cpu, 0x536E)
    words = cpu.writes
    clock = words[22, 1]
    if (cpu.read(0x20A8AB, 1) != 12 or clock != rom[0xC5F8C + effects[44]] or
            words[12, 0x54] != effects[46] * 80 or words[12, 0x55] != (-words[12, 0x54] & 65535) or
            effects[48] != 0 or effects[75] != 64):
        raise ValueError("Unexpected native Tremolo rate, depth, phase or mid EQ")
    tangents, gains = table_inputs(rom)
    mid = band_words(tangents[effects[74]], gains[0], False, effects[76])
    if tuple(coef & 65535 for coef in mid) != tuple(words[12, slot] for slot in (0x4D, 0x4C, 0x4B, 0x4A, 0x49)):
        raise ValueError("Unexpected H8 Tremolo mid EQ upload")
    slots = {"dry": (0x72, 0x73), "wet": (0x7A, 0x7B), "return": (0x4A, 0x5B),
             "to_reverb": (0x3A, 0x3B), "to_chorus": (0x0A, 0x0B)}
    mix = {name: [words[9, slot] for slot in addresses] for name, addresses in slots.items()}
    if mix != {"dry": [255, 255], "wet": [16, 16], "return": [24, 24],
               "to_reverb": [255, 255], "to_chorus": [255, 255]}:
        raise ValueError("Unexpected AnaWurl Tremolo mixer")
    Effects, image = load_software_engine(research, engine)
    config = configure_tremolo(Effects(image, sse=False), effects)
    if config[0] != clock * 64:
        raise ValueError("Software and H8 Tremolo clocks differ")
    hz = config[0] * 44100 / (4 * 2 ** 23)
    print(f"Staged AnaWurl Tremolo at {hz:.4f} Hz with a {HISTORY}-sample shared history.", flush=True)
    return {PROGRAM: {"tremolo": True, "routing": "insert", "mix_codes": mix,
                      "variation_settings": list(effects[41:80])}}, config


def write_tremolo(source, config):
    increment, values, filters = config
    source.write(f'_Static_assert(FMPM_TREMOLO_HISTORY == {HISTORY}, "Tremolo tap age");\n')
    source.write("static const struct fmpm_tremolo_config factory_tremolo = {\n")
    source.write(f"    {increment}, " + ", ".join(f"{value.hex()}f" for value in values) + ",\n")
    source.write("    " + ", ".join(map(floats, filters)) + "\n};\n")

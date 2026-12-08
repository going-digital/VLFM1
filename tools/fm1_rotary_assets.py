"""Stage the software Rotary Speaker with the H8 factory mixer, clock and mid EQ."""

from math import gcd
from struct import unpack_from

from capture_factory_delay import factory_route
from capture_factory_modulation import live_mixer
from capture_factory_reverb import capture_class
from check_nrpn import execute
from fm1_modulation_assets import floats, load_software_engine
from native_eq_tables import band_words, table_inputs


ROTARY = 69
HISTORY = 256
PHASE_PERIOD = 1 << 23
PHASE_OFFSETS = (0, 0x556000, 0x2AA000, 0x600000)
ENTRY = 0x22CD0


def software_rotary(oracle, effects):
    oracle.controller()
    oracle.control_call(0x28F80, 0, 11)
    params = [128 * hi + lo for hi, lo in zip(effects[43:63:2], effects[44:63:2])] + list(effects[74:80])
    for index, value in enumerate(params):
        oracle.control_call(0x29040, index, 127 if index == 9 else value)
    word = lambda offset: oracle.read32(oracle.state + offset)
    data = bytes(oracle.u.mem_read(word(0x5C), 3072))

    def gain(slot):
        return unpack_from("<f", data, 16 * slot)[0]

    increment = word(0x2A0)
    excursion = gain(0x75)
    shelves = tuple(tuple(gain(slot + i) for i in range(3)) for slot in (0x7E, 0xA7))
    if (word(0x17C) != 0x10000000 + ENTRY or word(0x2A4) != 2 * increment or
            tuple(word(slot) & (PHASE_PERIOD - 1) for slot in (0x2A8, 0x2B0, 0x2B8, 0x2BC)) != PHASE_OFFSETS or
            tuple(word(slot) for slot in (0x104, 0x118, 0x130, 0x144, 0x14C, 0x150)) != (2, 2, 2, 2, 1, 0) or
            tuple(tuple(gain(slot + i) for i in range(3)) for slot in (0x98, 0x9B)) != shelves or
            any(gain(slot) != excursion for slot in (0x85, 0x95, 0xA5)) or
            any(gain(slot) != -0.998046875 for slot in (0x83, 0x94, 0xA4)) or
            any(gain(slot) != 0.611328125 for slot in (0xB4, 0xB5, 0xB6, 0xB9, 0xBA, 0xBB)) or
            tuple(map(gain, (0xAA, 0xAD, 0xB2, 0xB8))) != (1.0, 0.0, 0.0, 0.0)):
        raise ValueError("Yamaha software Rotary Speaker layout differs from the C port")
    for tap, base in enumerate((0x6F, 0x7A, 0x89, 0x8E)):
        rate = (2 if tap == 3 else 1) * increment / PHASE_PERIOD
        start = 2 if tap == 0 else 1
        expected = 1 - 2 * rate, rate, -0.125
        if gain(base) != 0.5 or tuple(gain(base + start + i) for i in range(3)) != expected:
            raise ValueError("Yamaha software Rotary Speaker oscillator layout differs")
    return increment, excursion, shelves


def check_history(increment, excursion):
    for tap, offset in enumerate(PHASE_OFFSETS):
        step = increment * (2 if tap == 3 else 1)
        if not step:
            bounds = (0.0, 0.0)
        else:
            rate = step / PHASE_PERIOD
            keep = 1 - 2 * rate
            period = PHASE_PERIOD // gcd(step, PHASE_PERIOD)
            drive = []
            end = 0.0
            for i in range(1, period + 1):
                phase = (i * step - offset) & (PHASE_PERIOD - 1)
                triangle = phase ^ (PHASE_PERIOD - 1 if phase & (PHASE_PERIOD // 2) else 0)
                value = (triangle / (PHASE_PERIOD // 2) - 0.5) * rate
                drive.append(value)
                end = keep * end + value
            # Each later cycle lies between the startup and periodic trajectories.
            initial, periodic = 0.0, end / (1 - keep ** period)
            least, greatest = min(initial, periodic), max(initial, periodic)
            for value in drive:
                initial, periodic = keep * initial + value, keep * periodic + value
                least, greatest = min(least, initial, periodic), max(greatest, initial, periodic)
            bounds = (least, greatest)
        minimum, maximum = (2 + (value + 0.125) * 4 * excursion for value in bounds)
        # Allow for binary32 drift and the next interpolation sample.
        if minimum < 4 or maximum > HISTORY - 4:
            raise ValueError(f"Rotary Speaker tap {tap} leaves the compact ring: {minimum:.2f} to {maximum:.2f}")


def load_rotary(settings, rom, research, engine):
    analysis = research / "analysis"
    capture = capture_class(analysis)
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    Effects, image = load_software_engine(research, engine)
    tangents, gains = table_inputs(rom)
    records, configs = {}, []
    for index, (part, effects) in enumerate(settings):
        if effects[41:43] != bytes((ROTARY, 0)):
            continue
        if factory_route(effects, ROTARY) != "insert":
            raise ValueError(f"Unexpected Rotary Speaker route at factory index {index}")
        cpu = live_mixer(capture, rom, ram, part, effects)
        execute(cpu, 0x5090)
        execute(cpu, 0x536E)
        words = cpu.writes
        clock, depth = words[22, 1], words[23, 7]
        if (cpu.read(0x20A8AB, 1) != 11 or clock != rom[0xC5F8C + effects[44]] or
                tuple(words[23, slot] for slot in range(7, 14)) != (depth, depth, 96, depth, 96, depth, 96) or
                any(words[18, slot] != depth + 2 for slot in (30, 31, 37, 38, 43, 44, 49, 50))):
            raise ValueError(f"Unexpected H8 Rotary Speaker clock or tap uploads at factory index {index}")

        frequency, mid_gain, width = effects[74:77]
        mid = band_words(tangents[frequency], gains[abs(mid_gain - 64)], mid_gain < 64, width)
        if tuple(coef & 0xFFFF for coef in mid) != tuple(words[12, slot] for slot in (0x4D, 0x4C, 0x4B, 0x4A, 0x49)):
            raise ValueError(f"Unexpected H8 Rotary Speaker mid EQ at factory index {index}")
        software_clock, excursion, shelves = software_rotary(Effects(image, sse=False), effects)
        increment = clock * 64
        if abs(software_clock - increment) > 32:
            raise ValueError(f"Software and H8 Rotary Speaker clocks differ at factory index {index}")
        check_history(increment, excursion)
        configs.append((increment, excursion, shelves, tuple(value / 16384 for value in mid)))
        addresses = {"dry": (0x72, 0x73), "wet": (0x7A, 0x7B), "return": (0x4A, 0x5B),
                     "to_reverb": (0x3A, 0x3B), "to_chorus": (0x0A, 0x0B)}
        mix = {name: [words[9, slot] for slot in slots] for name, slots in addresses.items()}
        expected_mix = ([21, 21], [18, 18]) if index == 115 else ([255, 255], [16, 16])
        if ((mix["dry"], mix["wet"]) != expected_mix or
                any(mix[name] != [255, 255] for name in ("to_reverb", "to_chorus"))):
            raise ValueError(f"Unexpected H8 Rotary Speaker mixer at factory index {index}")
        records[index] = {"rotary": len(configs), "routing": "insert", "mix_codes": mix,
                          "variation_settings": list(effects[41:80])}
    if len(records) != 3:
        raise ValueError("Expected three factory Rotary Speaker inserts")
    print("Staged three Rotary Speaker inserts with native mixer, clock and mid EQ.", flush=True)
    return records, configs


def write_rotary(source, configs):
    source.write(f'_Static_assert(FMPM_ROTARY_HISTORY == {HISTORY}, "Checked Rotary history size");\n')
    source.write("static const struct fmpm_rotary_config factory_rotary[] = {\n")
    for increment, excursion, shelves, mid in configs:
        filters = "{" + ", ".join(map(floats, shelves)) + "}"
        source.write(f"    {{{increment}, {excursion.hex()}f, {filters}, {floats(mid)}}},\n")
    source.write("};\n")

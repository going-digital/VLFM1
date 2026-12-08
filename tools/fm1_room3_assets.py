"""Compile WackSax's archived Room 3 Variation schedule and H8 mixer."""

from struct import unpack_from

from capture_factory_delay import mix_codes
from capture_factory_modulation import live_mixer, send_cc
from capture_factory_reverb import capture_class
from check_nrpn import PART, execute
from fm1_modulation_assets import floats, integers, load_software_engine

ROOM3 = b"\x02\x02"
PROGRAM = 205
ENTRY = 0x251E0
WRITES = (0x100, 0x104, 0x108, 0x144, 0x14C, 0x158, 0x15C, 0x154, 0x13C)
READS = (0xF4, 0xF8, 0xFC, 0x134, 0x138, 0x148, 0x150, 0x140, 0x130)
LATE = ((0x118, 0x114, 0x110, 0x11C), (0x12C, 0x128, 0x124, 0x120))
ORDER = ((5, 4, 3, 6), (6, 5, 4, 3))
EARLY = 0x10C


def configure_room3(oracle, effects):
    oracle.controller()
    oracle.control_call(0x28F80, 3, 5)
    params = [128 * hi + lo for hi, lo in zip(effects[43:63:2], effects[44:63:2])] + list(effects[74:80])
    for index, value in enumerate(params):
        oracle.control_call(0x29040, index, 127 if index == 9 else value)
    if oracle.read32(oracle.state + 0x17C) != 0x10000000 + ENTRY:
        raise ValueError("Expected the archived Variation reverb routine")
    base = oracle.read32(oracle.state + 0x5C)
    coefficients = bytes(oracle.u.mem_read(base, 3072))

    def values(*slots):
        return tuple(unpack_from("<f", coefficients, 16 * slot)[0] for slot in slots)

    if (values(0x6D, 0x6E, 0xB9, 0xAC, 0xBB, 0xAE) != (0.5, 0.5, 0, 0, 1, 1) or
            values(0x8F, 0x93) != values(0x9C, 0xA0)):
        raise ValueError("Room 3 requires a different input or return matrix")

    lengths = [0] * len(WRITES)

    def tap(read, line, preceding):
        at = oracle.read32(oracle.state + read)
        offsets = [oracle.read32(oracle.state + write) for write in WRITES]
        age, neg_writer = min((((at - pos) & 131071) or (0 if i < preceding else 131072), -i)
                              for i, pos in enumerate(offsets))
        if -neg_writer != line or not 0 < age < 65535:
            raise ValueError("The Room 3 tap does not match the packed writer")
        lengths[line] = max(lengths[line], age + (line < preceding))
        return age

    ages = tuple(tap(read, line, line) for line, read in enumerate(READS))
    # These stages also read their delayed sample immediately after writing.
    for line in range(len(READS)):
        tap(READS[line], line, line + 1)
    early_age = tap(EARLY, 0, 7)
    late_ages = tuple(tuple(tap(read, line, 7 + side) for read, line in zip(LATE[side], ORDER[side]))
                      for side in range(2))
    return dict(lengths=tuple(lengths), ages=ages, early_age=early_age, late_ages=late_ages,
                input_filter=(values(0x6F, 0x70, 0x71), values(0x72, 0x73, 0x74)),
                input_feedback=values(0x75)[0],
                diffusion=tuple(values(*range(base, base + 4)) for base in (0x76, 0x7A, 0xAF, 0xA1)),
                feedback=tuple(values(base + 1, base + 2, base) for base in (0xA5, 0xA8, 0xB3, 0xB6)),
                early_gain=values(0x93)[0], late_gain=values(0x8F)[0])


def load_room3(settings, rom, research, engine):
    indices = [i for i, (_, effects) in enumerate(settings) if effects[41:43] == ROOM3]
    if indices != [PROGRAM]:
        raise ValueError("Expected only WackSax's factory Room 3 profile")
    part, effects = settings[PROGRAM]
    if part[20] != 0 or effects[67:69] != b"\1\0" or effects[92] != 127:
        raise ValueError("Expected WackSax's stereo Variation send at factory CC94 zero")
    analysis = research / "analysis"
    capture = capture_class(analysis)
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    cpu = live_mixer(capture, rom, ram, part, effects)
    execute(cpu, 0x5090)
    execute(cpu, 0x536E)
    writes = cpu.writes
    mix = mix_codes(rom, effects, writes)
    if cpu.read(0x20A8AB, 1) != 37 or mix != {
            "dry": [255, 255], "wet": [0, 0], "return": [16, 255],
            "to_reverb": [255, 255], "to_chorus": [16, 16]}:
        raise ValueError("Unexpected H8 WackSax Room 3 routing")

    for value in range(128):
        send_cc(cpu, 94, value)
        code = min(255, rom[0xC64F0 + value] + 8)
        if (cpu.read(PART + 20, 1) != value or tuple(writes[9, s] for s in (0x10, 0x11)) != (code, code) or
                tuple(writes[9, s] for s in (0x1D, 0x2D, 0x4A, 0x5B, 0x3A, 0x3B, 0x0A, 0x0B)) !=
                (255, 255, 16, 255, 255, 255, 16, 16)):
            raise ValueError(f"Unexpected WackSax mixer writes at CC94 {value}")
    for pan, expected in ((1, (0, 255)), (127, (255, 0))):
        send_cc(cpu, 10, pan)
        if (tuple(writes[9, s] for s in (0x10, 0x11)) != expected or
                tuple(writes[9, s] for s in (0x4A, 0x5B)) != (16, 255)):
            raise ValueError("WackSax's Room 3 send or return panning differs")

    Effects, image = load_software_engine(research, engine)
    config = configure_room3(Effects(image, sse=False), effects)
    history = sum(config["lengths"])
    print(f"Staged WackSax Room 3 with {history:,} history samples and verified all 128 H8 CC94 values.", flush=True)
    return {PROGRAM: {"room3": True, "routing": "system", "mix_codes": mix,
                      "variation_settings": list(effects[41:80])}}, config, history


def write_room3(source, config):
    source.write("static const struct fmpm_room3_config factory_room3 = {\n")
    for field, data in config.items():
        if field in ("lengths", "ages"):
            value = integers(data)
        elif field == "late_ages":
            value = "{" + ", ".join(map(integers, data)) + "}"
        elif field == "early_age":
            value = str(data)
        elif isinstance(data, float):
            value = data.hex() + "f"
        else:
            value = "{" + ", ".join(map(floats, data)) + "}"
        source.write(f"    .{field} = {value},\n")
    source.write("};\n")

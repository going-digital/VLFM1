"""Compile archived Yamaha reflection schedules into compact histories."""

from struct import unpack_from

from capture_factory_delay import mix_codes
from capture_factory_modulation import live_mixer
from capture_factory_reverb import capture_class
from check_nrpn import execute
from check_reverb_layout import packed_history_samples
from fm1_modulation_assets import floats, integers, load_software_engine

ER1_TYPE = b"\x09\x00"
ER_TYPE = b"\x09\x01"
GATE_REVERB_TYPE = b"\x0a\x00"
REVERSE_GATE_TYPE = b"\x0b\x00"
SOFTWARE_TYPES = {ER1_TYPE: 1, ER_TYPE: 2, GATE_REVERB_TYPE: 3, REVERSE_GATE_TYPE: 4}
NATIVE_TYPES = {ER1_TYPE: 22, ER_TYPE: 23, GATE_REVERB_TYPE: 24, REVERSE_GATE_TYPE: 25}
# Negative entries are stores. Processing order matters if a read aliases a
# store in the same frame of the source's 131072-sample ring.
SCHEDULE = (
    0xF4, -0x10C, 0xF4, 0x104, -0x114, 0x104, 0xF8, -0x118,
    0x12C, 0x124, 0x100, 0x128, 0x120, 0xFC, 0xF8,
    0x150, 0x148, 0x140, 0x138, 0x14C, 0x144, 0x13C,
    -0x158, 0x154, -0x15C, 0x130, 0x108, -0x11C, 0x108, 0x110, -0x134, 0x110,
)
PICKUPS = ((0x12C, 0x124, 0x100, 0x128, 0x120, 0xFC, 0xF8),
           (0x150, 0x148, 0x140, 0x138, 0x14C, 0x144, 0x13C))
DIFFUSION = ((0x81, 0x82, 0x84, 0x85), (0x88, 0x89, 0x8B, 0x8C),
             (0x8E, 0x8F, 0x97, 0x98), (0x7B, 0x7C, 0x7E, 0x7F))


def configure(oracle, effects):
    kind = effects[41:43]
    oracle.control_call(0x28F80, 2, SOFTWARE_TYPES[kind])
    parameters = [128 * hi + lo for hi, lo in zip(effects[43:63:2], effects[44:63:2])]
    parameters.extend(effects[74:80])
    for index, value in enumerate(parameters):
        # The hardware mixer will apply the saved wet level.
        oracle.control_call(0x29040, index, 127 if index == 9 else value)
    return decode(oracle, allow_pickup_feedback=kind == ER1_TYPE)


def decode(oracle, *, allow_pickup_feedback=False):
    base = oracle.read32(oracle.state + 0x5C)
    coefficients = bytes(oracle.u.mem_read(base, 3072))

    def values(*slots):
        return tuple(unpack_from("<f", coefficients, 16 * slot)[0] for slot in slots)

    if not allow_pickup_feedback and values(0x86) != (0,):
        raise ValueError("The reflection schedule has feedback into the pickup writer")
    if values(0x6D, 0x6E, 0xA0, 0xBB, 0xAD, 0xB1, 0xAF, 0xB2) != (0.5, 0.5, 1, 1, 0, 0, 1, 1):
        raise ValueError("Reflection schedule uses a different stereo or cross-feedback layout")

    offsets = {slot: oracle.read32(oracle.state + slot) & 131071 for slot in set(map(abs, SCHEDULE))}
    stores = [-slot for slot in SCHEDULE if slot < 0]
    written, routes = set(), {}
    for slot in SCHEDULE:
        if slot < 0:
            written.add(-slot)
            continue
        ages = [(offsets[slot] - offsets[store]) & 131071 for store in stores]
        age, _, store = min((age or (0 if store in written else 131072), -order, store)
                            for order, (age, store) in enumerate(zip(ages, stores)))
        route = store, age
        if routes.setdefault(slot, route) != route:
            raise ValueError("The reflection schedule changes a read's source within a frame")

    paths = ((0x114, (0x104,)), (0x118, PICKUPS[0] + PICKUPS[1]), (0x158, (0x154,)),
             (0x15C, (0x130,)), (0x11C, (0x108,)), (0x134, (0x110,)), (0x10C, (0xF4,)))
    lengths = []
    for store, reads in paths:
        if any(routes[slot][0] != store or not 0 < routes[slot][1] <= 65535 for slot in reads):
            raise ValueError("A reflection pickup falls outside the compact schedule")
        lengths.append(max(routes[slot][1] for slot in reads))
    if values(*DIFFUSION[-1]) == (0, 0, 0, 1):
        lengths[-1] = 0
    ages = tuple(tuple(routes[slot][1] for slot in side) for side in PICKUPS)
    return dict(lengths=tuple(lengths), ages=ages,
                input_filter=(values(0x6F, 0x70, 0x71), values(0x72, 0x73, 0x74)),
                diffusion=tuple(values(*slots) for slots in DIFFUSION),
                pickups=(values(0x9F, 0x9D, 0x9B, 0x9E, 0x9C, 0x9A, 0x99),
                         values(0xBA, 0xB8, 0xB6, 0xB4, 0xB9, 0xB7, 0xB5)),
                pickup_feedback=values(0x77, 0x78, 0x79, 0x86) if allow_pickup_feedback else (0, 0, 0, 0))


def load_early_ref(settings, reverb_lengths, rom, research, engine, demos, *,
                   early_ref1=False, early_ref2=True, gate_reverb=False, reverse_gate=False):
    analysis = research / "analysis"
    capture = demos.capture if demos else capture_class(analysis)
    ram = demos.ram if demos else (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    Effects, image = load_software_engine(research, engine)
    oracle = Effects(image, sse=False)
    oracle.controller()
    records, configurations = {}, []
    indices = {kind: [] for kind in NATIVE_TYPES}
    needed = 0
    factory_count = len(settings)
    all_settings = settings + (demos.settings if demos else [])
    enabled = {kind for kind, on in ((ER1_TYPE, early_ref1), (ER_TYPE, early_ref2),
                                     (GATE_REVERB_TYPE, gate_reverb), (REVERSE_GATE_TYPE, reverse_gate)) if on}
    for index, (part, effects) in enumerate(all_settings):
        kind = effects[41:43]
        if kind not in enabled or (index >= factory_count and kind != ER_TYPE):
            continue
        if effects[67:69] != b"\0\0":
            raise ValueError("Expected the selected reflection effects to be Variation inserts")
        gated = kind in (GATE_REVERB_TYPE, REVERSE_GATE_TYPE)
        if gated:
            native = live_mixer(capture, rom, ram, part, effects)
            execute(native, 0x5090)
            execute(native, 0x536E)
        else:
            native = capture(rom, ram, effects)
            native.execute()
        if native.read(0x20A8AB, 1) != NATIVE_TYPES[kind]:
            raise ValueError("Reflection configuration disagrees with the native algorithm selector")
        mix = mix_codes(rom, effects, native.writes)
        if gated and (mix["dry"] != [0, 0] or mix["to_reverb"] != [255, 255] or mix["to_chorus"] != [255, 255]):
            raise ValueError("Unexpected native gated reflection insert route")
        if kind == GATE_REVERB_TYPE and (mix["wet"] != [47, 47] or mix["return"] != [24, 24]):
            raise ValueError("Unexpected Claribo Gate Reverb return level")
        config = configure(oracle, effects)
        configurations.append(config)
        indices[kind].append(index)
        records[index] = {"early_ref": len(configurations), "routing": "insert",
                          "reflection_return": gated, "variation_settings": list(effects[41:80]), "mix_codes": mix}
        reverb = reverb_lengths[index] if index < factory_count else packed_history_samples(demos.reverb(effects))
        needed = max(needed, reverb + sum(config["lengths"]))
    if ((early_ref1 and indices[ER1_TYPE] != [110, 119]) or
            (early_ref2 and not indices[ER_TYPE]) or
            (gate_reverb and indices[GATE_REVERB_TYPE] != [108]) or
            (reverse_gate and indices[REVERSE_GATE_TYPE] != [8, 49, 50])):
        raise ValueError("Missing factory or demo reflection settings in the VL70-m ROM")
    print(f"Staged {len(indices[ER1_TYPE])} Early Ref 1, {len(indices[ER_TYPE])} Early Ref 2 and "
          f"{len(indices[GATE_REVERB_TYPE])} Gate Reverb and {len(indices[REVERSE_GATE_TYPE])} Reverse Gate profiles. "
          f"Maximum combined history: {needed:,} samples.", flush=True)
    return records, configurations, needed


def write_early_ref(source, configurations):
    source.write("static const struct fmpm_early_ref_config factory_early_ref_configs[] = {\n")
    for config in configurations:
        source.write("    {\n")
        for field, data in config.items():
            if field == "lengths":
                values = integers(data)
            elif field == "pickup_feedback":
                values = floats(data)
            else:
                row = integers if field == "ages" else floats
                values = "{" + ", ".join(row(side) for side in data) + "}"
            source.write(f"        .{field} = {values},\n")
        source.write("    },\n")
    source.write("};\n")

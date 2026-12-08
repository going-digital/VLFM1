"""Capture native factory Pitch Change setup and stage the C candidate."""

from capture_factory_delay import factory_route
from capture_factory_modulation import live_mixer
from capture_factory_reverb import capture_class
from check_nrpn import execute
from fm1_modulation_assets import integers

PITCH_CHANGE = 80
TAP_SPACING = 384

# Depths and sawtooth controls from the stock MU2000 Variation DSP. Keys
# are saved Coarse, Fine 1 and Fine 2 settings in the original XG encoding.
# Each row holds the two depths, phase increment, descending voice mask
# and measured difference between the right and left phase counters.
MU_PITCH = {
    (71, 64, 64): ((1256, 1256), 1664, 3, -8320),
    (64, 72, 56): ((672, 672), 32, 1, -160),
    (64, 74, 54): ((760, 760), 32, 1, 0),
    (71, 105, 64): ((1297, 1256), 1664, 3, -8320),
    (50, 74, 54): ((1126, 1146), 2048, 0, -64),
    (64, 69, 59): ((448, 448), 32, 1, -160),
    (64, 71, 57): ((600, 600), 32, 1, -160),
    (64, 75, 53): ((792, 792), 32, 1, -160),
}
MU_INITIAL_AGE = {0: 5, 1: 142}


def load_pitch_change(settings, reverb_lengths, rom, research):
    analysis = research / "analysis"
    capture = capture_class(analysis)
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    records, configurations = {}, []
    max_history = 0

    def capture_mixer(part, effects):
        cpu = live_mixer(capture, rom, ram, part, effects)
        execute(cpu, 0x5090)
        execute(cpu, 0x536E)
        if cpu.read(0x20A8AB, 1) != 18:
            raise ValueError("Unexpected native Pitch Change selector")
        return cpu.writes

    for index, (part, effects) in enumerate(settings):
        if effects[41:43] != bytes((PITCH_CHANGE, 0)):
            continue
        route = factory_route(effects, PITCH_CHANGE)
        if route is None:
            continue
        native = capture_mixer(part, effects)
        if any(native[18, tap + 4] - native[18, tap] != TAP_SPACING for tap in (0x1F, 0x27)):
            raise ValueError(f"Unexpected Pitch Change delay spacing for factory index {index}")

        initial = MU_INITIAL_AGE[effects[46]]
        depth, step, descending, right_phase = MU_PITCH[effects[44], effects[48], effects[50]]
        feedback = native[12, 0x5E]
        if feedback != native[12, 0x6D]:
            raise ValueError("Pitch Change feedback gains differ between voices")
        if feedback >= 32768:
            feedback -= 65536
        output = tuple(native[12, slot] for slot in (0x42, 0x43, 0x45, 0x46))
        if output == (0x4000, 0, 0, 0x4000) and feedback == 0:
            level, mono = 0x7FFF, 0
        elif output == (0x0E8B, 0, 0x0E8B, 0):
            level, mono = 0x1D17, 1
        else:
            raise ValueError("Pitch Change output routing differs from the measured profiles")
        configurations.append((initial, depth, step, level, feedback, right_phase, descending, mono))
        # Pitch Change uses a different insert balance table from Delay L/R.
        addresses = {"dry": (0x72, 0x73), "wet": (0x7A, 0x7B), "return": (0x4A, 0x5B),
                     "to_reverb": (0x3A, 0x3B), "to_chorus": (0x0A, 0x0B)}
        mix = {name: [native[9, slot] for slot in slots] for name, slots in addresses.items()}
        records[index] = {"pitch": len(configurations), "routing": route, "mix_codes": mix,
                          "variation_settings": list(effects[41:80])}
        max_history = max(max_history, reverb_lengths[index] + initial + TAP_SPACING + max(depth) + 1)
    if len(records) != 11 or sum(row["routing"] == "system" for row in records.values()) != 3:
        raise ValueError("Expected eight Pitch Change inserts and three system assignments")
    print(f"Staged 11 Pitch Change profiles. Maximum combined history: {max_history:,} samples.", flush=True)
    return records, configurations, max_history


def write_pitch_change(source, configurations):
    source.write(f"_Static_assert(FMPM_PITCH_TAP_SPACING == {TAP_SPACING}, \"Pitch Change tap spacing\");\n")
    source.write("static const struct fmpm_pitch_config factory_pitch_change[] = {\n")
    for age, depth, step, level, feedback, right_phase, descending, mono in configurations:
        source.write(f"    {{{age}, {integers(depth)}, {step}, {level}, {feedback}, {right_phase}, {descending}, {mono}}},\n")
    source.write("};\n")

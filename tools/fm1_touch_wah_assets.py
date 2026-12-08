"""Capture SynHarmo's Variation insert and FunkyGtr's post-Overdrive system route."""

from capture_factory_delay import factory_route
from capture_factory_inserts import POST_MONO_SEND_PAD
from capture_factory_modulation import live_mixer, send_cc
from capture_factory_reverb import capture_class
from check_nrpn import PART, execute


TOUCH_WAH = 82


def mixer_control(cpu, controller, value, voice_pc):
    # The mixer writes precede voice recalculation. Stop the trace at its
    # known unsupported instruction and check the already-written slots.
    try:
        send_cc(cpu, controller, value)
    except (RuntimeError, ValueError):
        if cpu.pc != voice_pc:
            raise


def trace_funky_gtr(cpu, part, effects, rom):
    if (effects[80:82] != b"\x4a\0" or effects[92] != 0 or part[20] != 125 or
            cpu.read(0x20A157, 1) != 1):
        raise ValueError("FunkyGtr did not select the post-Overdrive mono mixer")
    for value in range(128):
        code = min(255, rom[0xC64F0 + value] + POST_MONO_SEND_PAD)
        mixer_control(cpu, 94, value, 0x45C78)
        words = cpu.writes
        if (cpu.read(PART + 20, 1) != value or
                any(words[9, slot] != code for slot in (0x1D, 0x2D)) or
                any(words[9, slot] != 255 for slot in (0x10, 0x11, 0x3A, 0x3B, 0x0A, 0x0B)) or
                tuple(words[9, slot] for slot in (0x4A, 0x5B)) != (24, 24)):
            raise ValueError(f"Unexpected FunkyGtr Touch Wah route at CC94 {value}")
    for pan, direct in ((1, (18, 255)), (127, (255, 18))):
        mixer_control(cpu, 10, pan, 0x45C78)
        if (tuple(cpu.writes[9, slot] for slot in (0x4D, 0x5D)) != direct or
                tuple(cpu.writes[9, slot] for slot in (0x1D, 0x2D)) != (10, 10)):
            raise ValueError("FunkyGtr's Variation input followed direct pan")
    print("Verified FunkyGtr's post-Overdrive CC94 feed in slots 1D/2D: 255, 122, 26, 10, 10 "
          "at levels 0, 1, 64, 125, 127. Centered return slots 4A/5B are 24/24.", flush=True)


def configuration(words, cutoff_code, *, distortion):
    sensitivity_word, cutoff, resonance, drive = (words[12, slot] for slot in (0x4B, 0x39, 0x53, 0x71))
    expected = (0x3870, 0x33D0, 0xD556, 0x0ED9) if distortion else (0x2448, 0x1F45, 0xC85A, 0x0200)
    if (sensitivity_word, cutoff, resonance, drive) != expected:
        raise ValueError("Unexpected factory wah control words")

    if cutoff_code != (27 if distortion else 0):
        raise ValueError("Unexpected cutoff for the measured Touch Wah profile")
    return distortion


def load_touch_wah(settings, rom, research, *, system=False):
    analysis = research / "analysis"
    capture = capture_class(analysis)
    ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
    assignments = {index: factory_route(effects, TOUCH_WAH)
                   for index, (_, effects) in enumerate(settings) if effects[41] == TOUCH_WAH}
    if assignments != {77: "system", 90: None, 92: "insert", 116: None}:
        raise ValueError("Unexpected factory Touch Wah assignments")

    def mixer(index):
        part, effects = settings[index]
        cpu = live_mixer(capture, rom, ram, part, effects)
        execute(cpu, 0x5090)
        execute(cpu, 0x536E)
        if cpu.read(0x20A8AB, 1) != 19 + effects[42]:
            raise ValueError("Unexpected native Touch Wah selector")
        return cpu, part, effects

    funky, part, funky_effects = mixer(77)
    trace_funky_gtr(funky, part, funky_effects, rom)
    cpu, _, effects = mixer(92)
    words = cpu.writes
    if effects[42] != 1 or effects[67:69] != b"\0\0":
        raise ValueError("Expected Touch Wah+Dist on SynHarmo")
    mix_slots = {"dry": (0x72, 0x73), "wet": (0x7A, 0x7B), "return": (0x4A, 0x5B),
                 "to_reverb": (0x3A, 0x3B), "to_chorus": (0x0A, 0x0B)}
    mix = {name: [words[9, slot] for slot in slots] for name, slots in mix_slots.items()}
    if (mix["dry"] != [21, 21] or mix["wet"] != [18, 18] or
            any(mix[name] != [255, 255] for name in ("return", "to_reverb", "to_chorus")) or
            tuple(words[9, slot] for slot in (0x0C, 0x3C, 0x4C, 0x5C)) != (32, 33, 8, 8)):
        raise ValueError("Unexpected SynHarmo insert output and post-insert sends")
    for controller, slot, expected in ((91, 0x3C, (255, 26, 10)), (93, 0x0C, (255, 42, 26))):
        for value, code in zip((0, 64, 127), expected):
            mixer_control(cpu, controller, value, 0x16A92)
            if words[9, slot] != code or any(words[9, i] != 255 for i in (0x04, 0x46, 0x57)):
                raise ValueError(f"Unexpected SynHarmo post-insert send at CC{controller} {value}")
    print("Staged SynHarmo Touch Wah+Dist with dry/wet codes 21/18 and post-insert CC91/CC93 sends.", flush=True)
    profiles = [configuration(words, effects[46], distortion=True)]
    records = {92: {"touch_wah": 1, "routing": "insert", "mix_codes": mix,
                    "variation_settings": list(effects[41:80])}}
    if system:
        mix = {name: [funky.writes[9, slot] for slot in slots] for name, slots in mix_slots.items()}
        if funky_effects[42] != 0 or mix["dry"] != [255, 255] or mix["wet"] != [0, 0]:
            raise ValueError("Expected fully wet Touch Wah in FunkyGtr's system path")
        profiles.append(configuration(funky.writes, funky_effects[46], distortion=False))
        records[77] = {"touch_wah": 2, "routing": "system", "mix_codes": mix,
                       "variation_settings": list(funky_effects[41:80])}
        print("Staged FunkyGtr's plain Touch Wah and checked all 128 CC94 values.", flush=True)
    return records, profiles


def write_touch_wah(output, profiles):
    output.write("static const struct fmpm_touch_wah_config factory_touch_wah[] = {\n")
    for distortion in profiles:
        output.write(f"    {{.distortion = {int(distortion)}}},\n")
    output.write("};\n")

"""Bind captured effect configurations to the saved Yamaha parameter bytes."""

import re

BLOCK_STARTS = (0, 20, 41, 80, 104)


def initializer(path, name):
    text = path.read_text()
    match = re.search(rf"\b{re.escape(name)}(?:\s*\[[^]\n]*\])+\s*=\s*\{{(.*?)\n\}};", text, re.S)
    if match is None:
        raise ValueError(f"Missing {name} in {path}")
    return match[1]


def values(text):
    return tuple(int(item, 0) for item in re.findall(r"0x[0-9a-fA-F]+|\b[0-9]+\b", text))


def captured_keys(path):
    blocks = []
    for index, (start, end) in enumerate(zip(BLOCK_STARTS, BLOCK_STARTS[1:])):
        data = bytes(values(initializer(path, f"captured_block_{index}")))
        width = end - start
        if len(data) % width:
            raise ValueError(f"Invalid effect block width in {path}")
        blocks.append([data[offset:offset + width] for offset in range(0, len(data), width)])
    data = values(initializer(path, "captured_profiles"))
    if not data or len(data) % 5:
        raise ValueError(f"Invalid effect profile table in {path}")
    keys = set()
    for offset in range(0, len(data), 5):
        indices = data[offset:offset + 4]
        if any(index >= len(block) for block, index in zip(blocks, indices, strict=True)):
            raise ValueError(f"Invalid effect block index in {path}")
        keys.add(b"".join(block[index] for block, index in zip(blocks, indices, strict=True)))
    return keys


def capture_rows(layout, available):
    indexes = {}
    for name in ("eq", "drive", "amp"):
        rows = values(initializer(layout / f"{name}_assets.inc", f"factory_{name}_programs")) if name in available else ()
        indexes[name] = {program: row for row, program in enumerate(rows, 1)}
    reverb = values(initializer(layout / "reverb_assets.inc", "factory_reverb_index")) if "reverb" in available else ()
    if "reverb" in available and len(reverb) != 256:
        raise ValueError("Expected an effect capture reference for each factory voice")
    delays, delay_rows = {}, ()
    if "delay" in available:
        path = layout / "delay_assets.inc"
        delays = {int(a): int(b) for a, b in re.findall(r"\[(\d+)\]\s*=\s*(\d+)", initializer(path, "factory_delay_index"))}
        delay_rows = re.findall(r"\n    \{(.*?)\n    \},", initializer(path, "factory_delay_patches"), re.S)
    modulation = {}
    if "modulation" in available:
        body = initializer(layout / "modulation_assets.inc", "factory_modulation_patches")
        modulation = {int(index): values(row) for index, row in re.findall(r"\[(\d+)\]\s*=\s*([^\n]+)", body)}
        if any(len(row) != 6 for row in modulation.values()):
            raise ValueError("Expected six captured modulation fields")
    for voice in range(256):
        delay = delays.get(voice, 0)
        yield ((reverb[voice] + 1 if reverb else 0), delay,
               *(indexes[kind].get(voice, 0) for kind in ("eq", "drive", "amp")),
               modulation.get(voice, (0,) * 6)), delay_rows[delay - 1] if delay else None


def write_effect_profiles(layout, effect_settings, available):
    effect_settings = tuple(effect_settings)
    if len(effect_settings) != 256 or any(len(effects) != 104 for effects in effect_settings):
        raise ValueError("Expected the complete effect parameter block for each factory voice")
    profiles = {}
    for settings, (recipe, delay_parameters) in zip(effect_settings, capture_rows(layout, available), strict=True):
        entry = profiles.get(settings)
        if entry is not None:
            # Two differently numbered captures can contain the same coefficients.
            old, old_delay = entry
            if (old[0], old[2:], old_delay) != (recipe[0], recipe[2:], delay_parameters):
                raise ValueError("Identical effect settings produced different captured configurations")
        else:
            profiles[settings] = recipe, delay_parameters
    recipes = {recipe: i for i, recipe in enumerate(dict.fromkeys(recipe for recipe, _ in profiles.values()), 1)}
    with (layout / "effect_profiles.inc").open("w", encoding="ascii") as output:
        output.write("/* Captured configurations indexed by exact saved effect parameters. */\n")
        # Store each distinct block once. Combining four indices reconstructs
        # the complete key, including mixer bytes that affect the capture.
        indices = []
        for stage, (start, end) in enumerate(zip(BLOCK_STARTS, BLOCK_STARTS[1:])):
            blocks = dict.fromkeys(settings[start:end] for settings in profiles)
            if len(blocks) >= 255:
                raise ValueError("Effect block index must fit in a byte")
            indices.append({block: i for i, block in enumerate(blocks)})
            output.write(f"static const uint8_t captured_block_{stage}[][{end - start}] = {{\n")
            for block in blocks:
                output.write("    {" + ", ".join(map(str, block)) + "},\n")
            output.write("};\n")
        output.write("static const uint8_t captured_profiles[][5] = {\n")
        for settings, (recipe, _) in profiles.items():
            block_ids = [index[settings[start:end]] for index, start, end in
                         zip(indices, BLOCK_STARTS, BLOCK_STARTS[1:])]
            output.write("    {" + ", ".join(map(str, (*block_ids, recipes[recipe]))) + "},\n")
        output.write("};\n")
        output.write("static const struct fmpm_captured_effects captured_effects[] = {\n")
        for reverb, delay, eq, drive, amp, mod in recipes:
            chorus, phaser, left, right, send, variation = mod
            output.write(f"    {{{reverb}, {delay}, {eq}, {drive}, {amp}, "
                         f"{{{chorus}, {phaser}, {{{left}, {right}}}, {send}, {variation}}}}},\n")
        output.write("};\n")

"""Read ROM demo effect settings and build exact effect-parameter lookup tables."""

from dataclasses import dataclass

from capture_factory_reverb import capture_class
from check_reverb_layout import packed_history_samples


# Return, pan and send levels are handled by the mixer for the first two blocks.
REVERB_KEY = (*range(12), *range(14, 20))
CHORUS_KEY = (*range(20, 32), *range(35, 41))
VARIATION_KEY = (*range(41, 63), 67, 68, 71, 72, *range(74, 80))
VARIATION_INSERT_KEY = (*VARIATION_KEY, 65, 66)
DISTORTION_KEY = (*range(80, 93), *range(98, 104))


@dataclass
class DemoEffects:
    settings: list
    capture: object
    rom: bytes
    ram: bytes

    @classmethod
    def read(cls, research, rom):
        analysis = research / "analysis"
        demos = analysis / "emulation/all_demos"
        settings = []
        for folder in sorted(demos.glob("[0-9][0-9]_*")):
            snapshots = sorted(folder.glob("ram_*.bin"), key=lambda f: int(f.stem.split("_")[1]))
            if not snapshots:
                raise ValueError(f"Missing H8 effect snapshot for {folder.name}")
            image = snapshots[0].read_bytes()
            if len(image) != 65536:
                raise ValueError(f"Invalid H8 effect snapshot for {folder.name}")
            settings.append((image[0x4D14:0x4D80], image[0x5410:0x5478]))
        if len(settings) != 10:
            raise ValueError("Expected the ten ROM demo effect snapshots")
        ram = (analysis / "research/meg/density_recovery/case_0.ram").read_bytes()
        return cls(settings, capture_class(analysis), rom, ram)

    def reverb(self, effects):
        record = self.capture(self.rom, self.ram, effects).capture_reverb(effects[15])
        if packed_history_samples(record) > 27093:
            raise ValueError("Demo reverb exceeds the packed reverb capacity")
        return record


def effect_key(effects, offsets):
    return bytes(effects[i] for i in offsets)


def write_lookup(output, name, offsets, rows):
    """Each row ends with a one-based index. The search verifies the full key."""
    unique = {}
    for effects, index in rows:
        key = effect_key(effects, offsets)
        unique.setdefault(key, index)
    if not unique or any(not 1 <= index <= 255 for index in unique.values()):
        raise ValueError(f"Invalid lookup range for {name}")
    fixed = [i for i, column in enumerate(zip(*unique)) if len(set(column)) == 1] if len(unique) > 2 else []
    variable = [i for i in range(len(offsets)) if i not in fixed]
    first = next(iter(unique))
    pairs = [value for i in fixed for value in (offsets[i], first[i])]
    output.write(f"static const uint8_t {name}_fixed[] = {{{', '.join(map(str, (*pairs, 255)))}}};\n")
    span = ", ".join(str(offsets[i]) for i in variable)
    output.write(f"static const uint8_t {name}_offsets[] = {{{span}}};\n")
    output.write(f"static const uint8_t {name}[][sizeof({name}_offsets) + 1] = {{\n")
    for key, index in unique.items():
        values = ", ".join(map(str, (*(key[i] for i in variable), index)))
        output.write(f"    {{{values}}},\n")
    output.write("};\n")

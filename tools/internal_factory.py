"""Reproduce the VL70-m H8 Factory Set routine for the 64 Internal slots."""

from collections import Counter
from struct import pack

from pack_factory import BANK_START, PATCH_BYTES

SLOTS = 64
NATIVE_BYTES = 0xA3


def native_voices(rom):
    # Factory Set at 02329C calls 001DA4. It builds the records from presets
    # with the recipe at 049428, then applies the two per-slot edit tables.
    recipe = []
    source = 0
    for op, value in zip(rom[0x49428:0x4959A:2], rom[0x49429:0x4959A:2]):
        if op == 255:
            break
        if op not in range(5):
            raise ValueError("Invalid Yamaha Internal factory recipe")
        if op != 2:
            recipe.append((op, source if op == 0 else value))
        source += op in (0, 2)
    if source != NATIVE_BYTES or len(recipe) != 0x70:
        raise ValueError("Unexpected Yamaha Internal factory recipe length")
    for slot in range(SLOTS):
        bank, program = rom[0x4929C + 2 * slot:0x4929E + 2 * slot]
        if bank > 1 or program > 127:
            raise ValueError("Invalid Yamaha Internal factory model")
        at = BANK_START + (128 * bank + program) * PATCH_BYTES
        voice = rom[at:at + PATCH_BYTES]
        values = [voice, None, None, [bank], [program]]
        payload = bytearray(value if op == 1 else values[op][value] for op, value in recipe)
        payload.extend(voice[NATIVE_BYTES + 10:NATIVE_BYTES + 61])
        payload[0x0E] = (payload[0x0E] + rom[0x4931C + slot]) & 255
        vib = rom[0x4935C + 3 * slot:0x4935F + 3 * slot]
        if vib[0] != 255:
            payload[0x1B:0x1E] = vib
        if max(payload) > 127:
            raise ValueError(f"Internal slot {slot + 1} contains non-MIDI bytes")
        yield bytes(payload)


def pack_internal(rom):
    rows = list(native_voices(rom))
    baseline = bytes(min(Counter(column).items(), key=lambda item: (-item[1], item[0]))[0]
                     for column in zip(*rows))
    offsets = []
    data = bytearray()
    for row in rows:
        offsets.append(len(data))
        bitmap = bytearray((NATIVE_BYTES + 7) // 8)
        values = bytearray()
        for i, (value, default) in enumerate(zip(row, baseline)):
            if value != default:
                bitmap[i // 8] |= 1 << (i % 8)
                values.append(value)
        data.extend(bitmap + values)
    return baseline + pack("<64H", *offsets) + data


def write_internal_asset(path, rom):
    packed = pack_internal(rom)
    with path.open("w", encoding="ascii") as source:
        source.write("/* Generated from a local VL70-m ROM. */\n")
        source.write("static const uint8_t factory_internal[] = {\n")
        for at in range(0, len(packed), 16):
            source.write("    " + ", ".join(f"0x{byte:02x}" for byte in packed[at:at + 16]) + ",\n")
        source.write("};\n")

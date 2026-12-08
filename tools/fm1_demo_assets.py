"""Stage the VL70-m score events and their temporary voices for the FM-1."""

from pathlib import Path
import argparse
import json

from pack_factory import preset_tables
from replay_rom_demos import demo_events, demo_message, demo_voice


def pack_demo(events):
    data = bytearray()
    previous = 0
    count = 0
    for tick, message in events:
        if not demo_message(message):
            continue
        delta = tick - previous
        if delta < 0:
            raise ValueError("Demo events have to be ordered by tick")
        while delta >= 128:
            data.append((delta & 127) | 128)
            delta >>= 7
        data.append(delta)
        previous = tick
        count += 1
        status = message[0]
        expected = {0x80: 3, 0x90: 3, 0xb0: 3, 0xc0: 2, 0xd0: 2, 0xe0: 3}
        if status == 0xf0 and len(message) in (9, 10):
            if message[:4] != b"\xf0\x43\x10\x57" or message[-1] != 0xf7:
                raise ValueError(f"Unsupported demo SysEx {message.hex()}")
            data.extend((status, len(message)))
            data.extend(message)
        elif expected.get(status) != len(message) or any(value > 127 for value in message[1:]):
            raise ValueError(f"Unsupported demo MIDI {message.hex()}")
        elif status == 0xb0:
            data.extend(message[1:])
        elif status == 0x80 and not message[2]:
            data.extend((status, message[1]))
        else:
            if status == 0x80:
                status = 0x81
            data.append(status)
            data.extend(message[1:])
    return data, count, previous


def write_demo_assets(output, research, rom):
    emulation = research / "analysis/emulation"
    sources = sorted((emulation / "demos").glob("[0-9][0-9]_*.tsv"))
    if len(sources) != 10:
        raise ValueError(f"Expected ten ROM demo streams under {emulation}")
    tables = preset_tables(rom)
    descriptors = []
    size = 0
    with output.open("w", encoding="ascii") as source:
        def array(name, data):
            nonlocal size
            size += len(data)
            source.write(f"static const uint8_t {name}[] = {{\n")
            for offset in range(0, len(data), 24):
                source.write("    " + ", ".join(map(str, data[offset:offset+24])) + ",\n")
            source.write("};\n")
        for slot, path in enumerate(sources):
            events = demo_events(path)
            voice = demo_voice(path, events, emulation / "all_demos", tables)
            stream, count, _ = pack_demo(events)
            array(f"demo_score_{slot}", stream)
            record = "NULL"
            if voice is not None:
                record = f"demo_voice_{slot}"
                array(record, b"".join(voice))
            name = json.dumps(path.stem[3:].replace("_", " "))
            descriptors.append(f"    {{{name}, demo_score_{slot}, {record}, {count}}},\n")
        source.write("static const struct fmpm_demo_song demo_songs[] = {\n")
        source.writelines(descriptors)
        source.write("};\n")
    print(f"Staged all ten demo scores and their voices in {size:,} bytes.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("research", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    write_demo_assets(args.output, args.research, (args.research / "vl70m_swapped.bin").read_bytes())

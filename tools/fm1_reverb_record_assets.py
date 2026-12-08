"""Pack exact reverb capture words through shared dictionary-index patterns."""

from struct import pack, unpack

RECORD_WORDS = 148


def compact_records(records):
    words = [unpack(f"<{RECORD_WORDS}H", record) for record in records]
    patterns, tables, dictionary = {}, {}, []
    for word, column in enumerate(zip(*words)):
        # First occurrence gives equal index streams the same representation,
        # even when the corresponding dictionary values differ.
        values = tuple(dict.fromkeys(column))
        indices = {value: index for index, value in enumerate(values)}
        pattern = bytes(indices[value] for value in column)
        if values not in tables:
            tables[values] = len(dictionary)
            dictionary.extend(values)
        patterns.setdefault(pattern, []).append((tables[values], word))

    bits = 0
    groups, fields = [], []
    rows = [0] * len(records)
    for pattern, members in patterns.items():
        width = max(pattern).bit_length()
        for row, index in enumerate(pattern):
            rows[row] |= index << bits
        fields.extend(members)
        groups.append((bits, width, len(fields)))
        bits += width
    if not 0 < bits <= 65535 or len(fields) != RECORD_WORDS or len(dictionary) > 65536:
        raise ValueError("Reverb records exceed the compact dictionary layout")

    packed = [row.to_bytes((bits + 7) // 8, "little") for row in rows]
    for expected, row in zip(records, packed):
        decoded = [0] * RECORD_WORDS
        bits = int.from_bytes(row, "little")
        first = 0
        for start, width, end in groups:
            index = (bits >> start) & ((1 << width) - 1)
            for table, word in fields[first:end]:
                decoded[word] = dictionary[table + index]
            first = end
        if pack(f"<{RECORD_WORDS}H", *decoded) != expected:
            raise ValueError("Compact reverb expansion differs from the input capture")
    return groups, fields, dictionary, packed


def write_compact_records(output, records, write_bytes):
    groups, fields, dictionary, rows = compact_records(records)
    output.write(f"_Static_assert(FMPM_REVERB_RECORD_BYTES == {2 * RECORD_WORDS}, \"Reverb record size\");\n")
    output.write("static const struct fmpm_reverb_record_group factory_reverb_groups[] = {\n")
    for bit, width, end in groups:
        output.write(f"    {{{bit}, {width}, {end}}},\n")
    output.write("};\nstatic const struct fmpm_reverb_record_field factory_reverb_fields[] = {\n")
    for table, word in fields:
        output.write(f"    {{{table}, {word}}},\n")
    output.write("};\nstatic const uint16_t factory_reverb_dictionary[] = {\n")
    for first in range(0, len(dictionary), 12):
        output.write("    " + ", ".join(map(str, dictionary[first:first + 12])) + ",\n")
    output.write(f"}};\nstatic const uint8_t factory_reverb_codes[][{len(rows[0])}] = {{\n")
    for row in rows:
        output.write("    {\n")
        write_bytes(output, row)
        output.write("    },\n")
    output.write("};\n")

    size = 4 * (len(groups) + len(fields)) + 2 * len(dictionary) + sum(map(len, rows))
    print(f"Compacted {len(records)} reverb captures from {2 * RECORD_WORDS * len(records):,} to {size:,} bytes "
          f"with {len(groups)} shared index patterns.", flush=True)

"""Extract Yamaha's mono EQ inputs and corrections for binary32 setup."""

from itertools import product
from struct import Struct, unpack_from


FLOAT = Struct("<f")


def f32(value):
    return FLOAT.unpack(FLOAT.pack(value))[0]


def table_inputs(rom):
    return unpack_from(">59f", rom, 0xC5D98), unpack_from(">13f", rom, 0xC5EC8)


def band_words(tangent, gain, cut, width, high=False, native=True):
    """H8 00B6D4 uses binary64 for some sums and ratios, narrowing at stores."""
    numerator_gain = 1.0 if cut else gain
    denominator_gain = gain if cut else 1.0
    if high:
        denom = f32(denominator_gain + tangent)
        coefficients = (f32(numerator_gain + tangent) / denom,
                        f32(tangent - numerator_gain) / denom,
                        0.0, f32(denominator_gain - tangent) / denom, 0.0)
    elif not width:
        n = f32(tangent * numerator_gain)
        d = f32(tangent * denominator_gain)
        denom = f32(1.0 + d)
        if native:
            coefficients = ((1.0 + n) / denom, (n - 1.0) / denom, 0.0, (1.0 - d) / denom, 0.0)
        else:
            coefficients = (f32(1.0 + n) / denom, f32(n - 1.0) / denom,
                            0.0, f32(1.0 - d) / denom, 0.0)
    else:
        squared = f32(tangent * tangent)
        q_term = f32(tangent / f32(width / 10.0))
        n = f32(q_term * numerator_gain)
        d = f32(q_term * denominator_gain)
        if native:
            denom = f32(1.0 + squared + d)
            b0 = f32(1.0 + squared + n) / denom
            b1 = (2.0 * squared - 2.0 if cut else f32(2.0 * squared - 2.0)) / denom
            b2 = (1.0 + squared - n) / denom
            a2 = (d - squared - 1.0) / denom
        else:
            denom = f32(1.0 + f32(squared + d))
            b0 = f32(1.0 + f32(squared + n)) / denom
            b1 = f32(2.0 * squared - 2.0) / denom
            b2 = f32(1.0 + f32(squared - n)) / denom
            a2 = f32(f32(d - squared) - 1.0) / denom
        coefficients = (b0, b1, b2, -b1, a2)
    scale = 2048 if high else 16384
    return tuple(int(f32(value) * scale + (0.5 if value >= 0 else -0.5)) for value in coefficients)


def corrections(tangents, gains):
    lows = product(range(52, 77), range(4, 41), (0,))
    mids = product(range(52, 77), range(14, 55), range(10, 121))
    records = []
    for combinations in (lows, mids):
        for gain, frequency, width in combinations:
            inputs = tangents[frequency], gains[abs(gain - 64)], gain < 64, width
            native = band_words(*inputs)
            compact = band_words(*inputs, native=False)
            mask = 0
            for index, (n, c) in enumerate(zip(native, compact)):
                difference = n - c
                if not -1 <= difference <= 1:
                    raise ValueError("EQ roundoff exceeds one coefficient step")
                if difference:
                    mask |= (1 if difference > 0 else 2) << (2 * index)
            if mask:
                key = ((gain - 52) << 13) | (frequency << 7) | width
                records.append((key << 10) | mask)
    return sorted(records)


def write_tables(source, rom):
    tangents, gains = table_inputs(rom)
    difference = corrections(tangents, gains)
    source.write("static const uint32_t native_eq_corrections[] = {\n")
    for record in difference:
        source.write(f"    UINT32_C(0x{record:08x}),\n")
    source.write("};\nstatic const struct fmpm_eq_tables native_eq_tables = {\n")
    for name, values in (("tangent", tangents[4:]), ("gain", gains)):
        source.write(f"    .{name} = {{\n")
        for value in values:
            source.write(f"        {value.hex()}f,\n")
        source.write("    },\n")
    source.write(f"    .corrections = native_eq_corrections, .correction_count = {len(difference)},\n}};\n")

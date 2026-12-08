/* Forward ZX0 v2 streams, encoded by Salvador. */
#include "memory.h"

struct patch_bits {
    const uint8_t *next, *end;
    unsigned bits;
    int failed;
};

static unsigned patch_bit(struct patch_bits *stream)
{
    unsigned bits = stream->bits << 1;
    /* A one below the data bits marks the end of the current byte. */
    if (!(bits & 255)) {
        if (stream->next == stream->end) {
            stream->failed = 1;
            return 1;
        }
        bits = ((unsigned)*stream->next++ << 1) | 1;
    }
    stream->bits = bits;
    return (bits >> 8) & 1;
}

static unsigned patch_elias(struct patch_bits *stream, unsigned control, unsigned invert)
{
    unsigned value = 1;
    while (!control) {
        if (value > FMPM_PATCH_GROUP_BYTES) {
            stream->failed = 1;
            return 0;
        }
        value = (value << 1) | (patch_bit(stream) ^ invert);
        control = patch_bit(stream);
    }
    return value;
}

static int patch_zx0(const uint8_t *input, const uint8_t *end, uint8_t *out, unsigned capacity)
{
    struct patch_bits stream = {.next = input, .end = end};
    unsigned pos = 0, distance = 1, literals = 1;
    while (!stream.failed) {
        if (literals) {
            unsigned length = patch_elias(&stream, patch_bit(&stream), 0);
            if (stream.failed || length > capacity - pos || length > (size_t)(end - stream.next))
                return 0;
            memcpy(out + pos, stream.next, length);
            stream.next += length;
            pos += length;
        }
        unsigned length;
        if (patch_bit(&stream)) {
            unsigned high = patch_elias(&stream, patch_bit(&stream), 1);
            if (high == 256)
                return !stream.failed && pos == capacity && stream.next == end;
            if (stream.failed || high > 255 || stream.next == end)
                return 0;
            unsigned low = *stream.next++;
            distance = (high << 7) - (low >> 1);
            length = patch_elias(&stream, low & 1, 0) + 1;
        } else {
            if (!literals) {
                literals = 1;
                continue;
            }
            length = patch_elias(&stream, patch_bit(&stream), 0);
        }
        if (stream.failed || distance > pos || length > capacity - pos)
            return 0;
        const uint8_t *from = out + pos - distance;
        uint8_t *to = out + pos;
        pos += length;
        if (distance >= length) {
            memcpy(to, from, length);
        } else if (distance == 1) {
            memset(to, *from, length);
        } else {
            /* Forward copying preserves matches that refer to their own output. */
            while (length >= 4) {
                *to++ = *from++;
                *to++ = *from++;
                *to++ = *from++;
                *to++ = *from++;
                length -= 4;
            }
            while (length--)
                *to++ = *from++;
        }
        literals = 0;
    }
    return 0;
}

struct patch_curve {
    uint16_t first;
    uint8_t points, lanes, width;
};

#include "patch_curves.inc"

static unsigned patch_pair(unsigned hi, unsigned lo)
{
    return ((hi & 127) << 7) | (lo & 127);
}

static void patch_write_pair(uint8_t *out, unsigned hi, unsigned lo, unsigned value)
{
    out[0] = (uint8_t)((hi & 128) | (value >> 7));
    out[1] = (uint8_t)((lo & 128) | (value & 127));
}

static int patch_signed_delta(unsigned packed)
{
    int magnitude = (int)(packed >> 1);
    return (packed & 1) ? -magnitude - 1 : magnitude;
}

static void patch_restore(uint8_t *record)
{
    for (unsigned i = 0; i < sizeof patch_curves / sizeof patch_curves[0]; ++i) {
        const struct patch_curve *curve = &patch_curves[i];
        uint8_t *row = record + curve->first;
        uint8_t key = 0;
        unsigned previous[2] = {0, 0};
        for (unsigned point = 0; point < curve->points; ++point) {
            key = (uint8_t)(key + *row);
            *row++ = key;
            for (unsigned lane = 0; lane < curve->lanes; ++lane) {
                if (curve->width == 1) {
                    previous[lane] = (uint8_t)(previous[lane] + *row);
                    *row++ = (uint8_t)previous[lane];
                } else {
                    previous[lane] = (previous[lane] + patch_pair(row[0], row[1])) & 16383;
                    patch_write_pair(row, row[0], row[1], previous[lane]);
                    row += 2;
                }
            }
        }
    }

    enum { NOTE_COUNT = 128, TUNING = 0xA3 + 0x3EB, DETUNE = 0xA3 + 0x4EB };
    uint8_t planes[2 * NOTE_COUNT];
    for (unsigned i = 0; i < sizeof planes; ++i)
        planes[i] = record[TUNING + i];
    unsigned base = 0;
    uint8_t detune = 0;
    for (unsigned key = 0; key < NOTE_COUNT; ++key) {
        unsigned hi = planes[key], lo = planes[NOTE_COUNT + key];
        base = (base + (unsigned)patch_signed_delta(patch_pair(hi, lo))) & 16383;
        patch_write_pair(record + TUNING + 2 * key, hi, lo, base);
        detune = (uint8_t)(detune + patch_signed_delta(record[DETUNE + key]));
        record[DETUNE + key] = detune;
    }
}

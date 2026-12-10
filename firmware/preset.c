#include "internal_voice.h"

#include "memory.h"

_Static_assert(sizeof(struct fmpm_preset_tables) == 1128, "Packed preset table format");

void fmpm_voice_overrides_default(struct fmpm_voice_overrides *edit, const struct fmpm_preset_tables *tables)
{
    memcpy(edit->tone, tables->part_defaults + 0x15, sizeof(edit->tone));
    memcpy(edit->receive, tables->part_defaults + 0x29, sizeof(edit->receive));
    memcpy(edit->pitch, tables->part_defaults + 0x62, sizeof(edit->pitch));
    memcpy(edit->eq, tables->part_defaults + 0x69, sizeof(edit->eq));
    memcpy(edit->misc, tables->extra_defaults + 3, sizeof(edit->misc));
    edit->model_options = 0;
}

void fmpm_voice_overrides_apply(struct fmpm_preset *preset, const struct fmpm_voice_overrides *edit)
{
    memcpy(preset->part + 0x15, edit->tone, sizeof(edit->tone));
    memcpy(preset->part + 0x29, edit->receive, sizeof(edit->receive));
    memcpy(preset->part + 0x62, edit->pitch, sizeof(edit->pitch));
    memcpy(preset->part + 0x69, edit->eq, sizeof(edit->eq));
    memcpy(preset->extra + 3, edit->misc, sizeof(edit->misc));
    preset->model_options = edit->model_options & (FMPM_MODEL_RESONATOR | FMPM_MODEL_TRANSITION_TIMING);
}

uint8_t *fmpm_voice_override_part(struct fmpm_voice_overrides *edit, unsigned address)
{
    if (address >= 0x15 && address <= 0x1c)
        return &edit->tone[address - 0x15];
    if (address >= 0x29 && address <= 0x39)
        return &edit->receive[address - 0x29];
    if (address >= 0x62 && address <= 0x65)
        return &edit->pitch[address - 0x62];
    if (address >= 0x69 && address <= 0x6b)
        return &edit->eq[address - 0x69];
    return NULL;
}

void fmpm_preset_init(struct fmpm_preset *preset, const struct fmpm_preset_tables *tables)
{
    memset(preset, 0, sizeof(*preset));
    memcpy(preset->part, tables->part_defaults, sizeof(preset->part));
    memcpy(preset->extra, tables->extra_defaults, sizeof(preset->extra));
}

int fmpm_preset_load(struct fmpm_preset *preset, const struct fmpm_preset_tables *tables,
                     const uint8_t record[FMPM_PATCH_BYTES])
{
    return fmpm_preset_load_parts(preset, tables, record, record + FMPM_PATCH_COMMON_BYTES, NULL);
}

int fmpm_preset_load_parts(struct fmpm_preset *preset, const struct fmpm_preset_tables *tables,
                           const uint8_t *common, const uint8_t *element, const uint8_t *controls)
{
    const struct {
        uint8_t *destination;
        size_t capacity;
        const uint8_t *map;
        size_t count;
    } fields[] = {
        {preset->header, sizeof(preset->header), tables->header_map, sizeof(tables->header_map)},
        {preset->part, sizeof(preset->part), tables->part_map, sizeof(tables->part_map)},
        {preset->effects, sizeof(preset->effects), tables->effects_map, sizeof(tables->effects_map)},
        {preset->effects, sizeof(preset->effects), tables->extra_effects_map, sizeof(tables->extra_effects_map)},
    };

    for (size_t field = 0; field < sizeof(fields) / sizeof(fields[0]); ++field)
        for (size_t index = 0; index < fields[field].count; ++index)
            if (fields[field].map[index] >= fields[field].capacity)
                return -1;

    /* Bytes absent from the saved effect block are reserved. A voice recall
     * derives its entire effect configuration from the new record. */
    memset(preset->effects, 0, sizeof(preset->effects));
    size_t source = 0;
    for (size_t field = 0; field < sizeof(fields) / sizeof(fields[0]); ++field)
        for (size_t index = 0; index < fields[field].count; ++index)
            fields[field].destination[fields[field].map[index]] = common[source++];

    memcpy(preset->element, element, sizeof(preset->element));
    if (controls)
        memcpy(preset->element, controls, FMPM_INTERNAL_CONTROLS);
    preset->model_options = 0;
    return 0;
}

static int clamp(int value, int minimum, int maximum)
{
    return value < minimum ? minimum : value > maximum ? maximum : value;
}

static int signed7(uint8_t value)
{
    return (value & 63) - (value & 64);
}

int fmpm_preset_mode(const struct fmpm_preset *preset)
{
    unsigned model = preset->element[0x2a0];
    return model < 4 ? (int)(1 - (model & 1)) : -1;
}

static uint8_t transposed_key(const struct fmpm_preset *preset, uint8_t midi_key, int8_t coarse_tuning)
{
    int shift = (preset->part[8] & 127) - 64;
    return (uint8_t)clamp(midi_key + shift + coarse_tuning + signed7(preset->element[0x3f]), 0, 127);
}

uint8_t fmpm_preset_event_key(const struct fmpm_preset *preset, uint8_t midi_key)
{
    return transposed_key(preset, midi_key, 0);
}

int fmpm_preset_note_keys(const struct fmpm_preset *preset, uint8_t midi_key, int8_t coarse_tuning,
                          uint8_t *event_key)
{
    int key = *event_key = transposed_key(preset, midi_key, coarse_tuning);
    int low = preset->element[0x42];
    int high = preset->element[0x43];
    if (low > high || high > 127)
        return -1;
    if (high - low < 11)
        return clamp(key, low, high);

    while (key > high)
        key -= 12;
    while (key < low)
        key += 12;
    return key;
}

int fmpm_preset_control_key(const struct fmpm_preset *preset, uint8_t midi_key)
{
    uint8_t event_key;
    return fmpm_preset_note_keys(preset, midi_key, 0, &event_key);
}

static unsigned curve_kind(const uint8_t *element, unsigned index, unsigned kind)
{
    if (index == 26) {
        unsigned reed = element[0x18a] == 1 ? 1u : 0u;
        return (element[0x1f4] == 0 ? 13u : 10u) + reed;
    }
    if (index == 3 && element[0x63] == 1)
        return 3;
    if (index == 41)
        return element[0x2e1] == 1;
    return kind;
}

struct curve_format {
    uint8_t lanes, bytes;
    uint8_t base_positive, base_negative, offset_positive, offset_negative;
    int16_t minimum, maximum;
};

/* Two-byte values split the upper bits from the low seven bits. Kind 13
 * shares the unsigned byte encoding of kind 2, with a wider output clamp. */
static const struct curve_format formats[] = {
    {1, 1, 127, 0, 63, 64, 0, 127},
    {1, 1, 63, 64, 63, 64, -64, 63},
    {1, 2, 1, 0, 0, 1, 0, 255},
    {1, 2, 0, 1, 0, 1, -128, 127},
    {2, 1, 127, 0, 63, 64, 0, 127},
    {2, 1, 63, 64, 63, 64, -64, 63},
    {2, 2, 1, 0, 0, 1, 0, 255},
    {2, 2, 0, 1, 0, 1, -128, 127},
    {1, 2, 7, 0, 3, 4, 0, 1023},
    {1, 2, 3, 4, 3, 4, -512, 511},
    {2, 2, 7, 0, 3, 4, 0, 1023},
    {2, 2, 3, 4, 3, 4, -512, 511},
    {1, 2, 1, 2, 1, 2, -256, 255},
    {2, 2, 1, 0, 0, 1, 0, 256},
    {2, 2, 0, 1, 0, 1, -128, 127},
};

static int curve_decode(const uint8_t *bytes, unsigned width, int positive, int negative)
{
    int upper = (bytes[0] & positive) - (bytes[0] & negative);
    return width == 1 ? upper : upper * 128 + (bytes[1] & 127);
}

bool fmpm_preset_edit_curve(uint8_t *element, const struct fmpm_preset_tables *tables,
                           unsigned group, unsigned lane, unsigned point, int value_step,
                           int key_step, struct fmpm_curve_edit *view)
{
    if (group >= FMPM_CURVE_GROUPS)
        return false;
    const uint8_t *descriptor = tables->group[group];
    unsigned kind = curve_kind(element, group, descriptor[2]);
    if (kind >= sizeof(formats) / sizeof(formats[0]))
        return false;
    const struct curve_format *format = &formats[kind];
    unsigned offset = (unsigned)descriptor[0] * 256 + descriptor[1];
    unsigned bases = format->bytes * format->lanes, stride = bases + 1, points = descriptor[3];
    if (offset + bases + points * stride > FMPM_ELEMENT_BYTES)
        return false;
    lane %= format->lanes;
    point %= points + 1;
    uint8_t *first = element + offset + bases;
    uint8_t *key = point ? first + (point - 1) * stride : NULL;
    uint8_t *raw = (key ? key + 1 : element + offset) + lane * format->bytes;
    int positive = point ? format->offset_positive : format->base_positive;
    int negative = point ? format->offset_negative : format->base_negative;
    int scale = format->bytes == 2 ? 128 : 1;
    int previous = curve_decode(raw, format->bytes, positive, negative);
    int minimum = -negative * scale, maximum = (positive + 1) * scale - 1;
    int value = clamp(previous + clamp(value_step, -4096, 4096), minimum, maximum);
    bool changed = value != previous;
    if (changed) {
        int lower = (unsigned)value & (scale - 1);
        int upper = (value - lower) / scale;
        raw[0] = (uint8_t)(upper < 0 ? 2 * negative + upper : upper);
        if (scale > 1)
            raw[1] = (uint8_t)lower;
    }
    if (key && key_step) {
        int low = 0, high = 127;
        for (unsigned i = 0; i < points; ++i) {
            unsigned other = first[i * stride];
            if (other < 128) {
                if (i + 1 < point && (int)other > low)
                    low = (int)other;
                if (i + 1 > point && (int)other < high)
                    high = (int)other;
            }
        }
        if (low <= high) {
            uint8_t next = (uint8_t)clamp(clamp(*key, 0, 127) + clamp(key_step, -127, 127), low, high);
            changed |= next != *key;
            *key = next;
        }
    }
    *view = (struct fmpm_curve_edit){.value = (int16_t)value, .minimum = (int16_t)minimum,
        .maximum = (int16_t)maximum, .lanes = format->lanes, .points = (uint8_t)points, .key = key ? *key : 0};
    return changed;
}

static int curve_interpolate(int left, int right, unsigned distance, unsigned span)
{
    if (distance == 0)
        return left;
    int32_t delta = right - left;
    uint32_t magnitude = (uint32_t)(delta < 0 ? -delta : delta);
    uint32_t slope = magnitude * (UINT32_C(32768) / span) / 256;
    uint32_t scaled = slope * distance;
    /* The H8's signed shift rounds a descending slope toward minus infinity. */
    return delta < 0 ? left - (int)((scaled + 127) / 128) : left + (int)(scaled / 128);
}

int fmpm_preset_curve(const struct fmpm_preset *preset, const struct fmpm_preset_tables *tables,
                      unsigned group_index, unsigned key, unsigned lane, int16_t *value)
{
    if (group_index >= FMPM_CURVE_GROUPS || key > 127 || value == NULL)
        return -1;
    const uint8_t *descriptor = tables->group[group_index];
    unsigned kind = curve_kind(preset->element, group_index, descriptor[2]);
    if (kind >= sizeof(formats) / sizeof(formats[0]))
        return -1;
    const struct curve_format *format = &formats[kind];
    unsigned bases = format->bytes * format->lanes;
    unsigned stride = bases + 1;
    unsigned points = descriptor[3];
    unsigned offset = (unsigned)descriptor[0] * 256 + descriptor[1];
    if (lane >= format->lanes || points == 0 || offset + bases + stride * points > sizeof(preset->element))
        return -1;

    const uint8_t *data = preset->element + offset + lane * format->bytes;
    const uint8_t *point = preset->element + offset + bases;
    int base = curve_decode(data, format->bytes, format->base_positive, format->base_negative);
    unsigned left_key = 0;
    unsigned lane_offset = 1 + lane * format->bytes;
    int left = curve_decode(point + lane_offset, format->bytes,
                            format->offset_positive, format->offset_negative);
    /* The H8 treats an out-of-range first point as the end of the cache.
     * After the first point, it skips rows outside the ascending key range. */
    if (point[0] >= 128)
        points = 0;
    for (unsigned index = 0; index < points; ++index, point += stride) {
        unsigned right_key = point[0];
        if (right_key < left_key || right_key >= 128)
            continue;
        int right = curve_decode(point + lane_offset, format->bytes,
                                 format->offset_positive, format->offset_negative);
        if (key < right_key) {
            left = curve_interpolate(left, right, key - left_key, right_key - left_key);
            break;
        }
        left_key = right_key;
        left = right;
    }
    *value = (int16_t)clamp(base + left, format->minimum, format->maximum);
    return 0;
}

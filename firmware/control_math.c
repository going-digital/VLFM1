#include "control_math.h"

_Static_assert(sizeof(struct fmpm_modulation_tables) == 384, "Packed modulation table format");

static int32_t floor_shift(int32_t value, unsigned bits)
{
    int32_t divisor = INT32_C(1) << bits;
    return value / divisor - (value < 0 && value % divisor != 0);
}

static int32_t clamp(int32_t value, int32_t low, int32_t high)
{
    return value < low ? low : value > high ? high : value;
}

static int signed_byte(uint8_t value)
{
    return value <= INT8_MAX ? value : (int)value - 256;
}

static int depth(const uint8_t bytes[2])
{
    return signed_byte((uint8_t)(((bytes[0] & 1) * 128) + (bytes[1] & 127)));
}

static bool unassigned(unsigned source)
{
    return source == 0 || source == 32;
}

int fmpm_assigned_control(const struct fmpm_modulation_tables *tables, const uint8_t *element,
                          const uint8_t sources[128], unsigned offset,
                          enum fmpm_modulation_kind kind, bool velocity_bias)
{
    const uint8_t *control = element + offset;
    unsigned source = control[0] & 127;
    int sensitivity = depth(control + 1);
    if (unassigned(source)) {
        switch (kind) {
        case FMPM_MOD_PRESSURE: return 127;
        case FMPM_MOD_CENTERED: return 64;
        case FMPM_MOD_AMOUNT: return 0;
        case FMPM_MOD_OFFSET: return signed_byte((uint8_t)(sensitivity < 0 ? -sensitivity : 0));
        }
    }
    int value = sources[source] & 127;
    if (kind == FMPM_MOD_CENTERED) {
        if (control[5] == 1)
            value = value / 2 + 64;
        else if (value <= 64)
            sensitivity = -depth(control + 3);
        return signed_byte((uint8_t)(64 + floor_shift(floor_shift(sensitivity + 1, 1) * (value - 64), 6)));
    }
    if (sensitivity < 0)
        value = 127 - value;
    else if (kind != FMPM_MOD_PRESSURE && offset == 15 && source == 97 && velocity_bias)
        value = fmpm_softened_velocity((uint8_t)value);
    int shape = (control[3] & 63) - (control[3] & 64);
    int curved = shape >= 0 ? floor_shift(value * (16 - shape) + tables->shape[value] * shape, 4)
                           : 127 - floor_shift((127 - value) * (16 + shape) - tables->shape[127 - value] * shape, 4);
    int scale = (sensitivity < 0 ? -sensitivity : sensitivity) + 1;
    int result = kind == FMPM_MOD_PRESSURE ? 127 - floor_shift((127 - curved) * scale, 7)
                                          : floor_shift(curved * scale, 7);
    return signed_byte((uint8_t)result);
}

int fmpm_part_control(const uint8_t *extra, const uint8_t sources[128], unsigned offset,
                      enum fmpm_modulation_kind kind, int input)
{
    unsigned source = extra[offset] & 127;
    int sensitivity = extra[offset + 1] - 64;
    if (unassigned(source) || sensitivity == 0)
        return input;
    int value = sources[source] & 127;
    if (kind == FMPM_MOD_PRESSURE) {
        int attenuation = sensitivity < 0 ? ((-2 * sensitivity + (-sensitivity >> 5)) * value) >> 7
                                          : ((2 * sensitivity + (sensitivity & 4)) * (127 - value)) >> 7;
        return floor_shift(input * (128 - attenuation), 7);
    }
    int adjustment;
    if (kind == FMPM_MOD_CENTERED)
        adjustment = floor_shift(floor_shift(sensitivity + 1, 1) * (value - 64), 5);
    else if (sensitivity < 0)
        adjustment = (-sensitivity * (127 - value)) >> 6;
    else
        adjustment = (value * (2 * sensitivity + (sensitivity & 4))) >> 7;
    return clamp(input + adjustment, 0, 127);
}

uint8_t fmpm_pressure_level(const struct fmpm_preset *preset,
                            const struct fmpm_modulation_tables *tables, const uint8_t sources[128],
                            struct fmpm_envelope *envelope, const struct fmpm_envelope_config *config,
                            uint8_t modulation)
{
    int base = fmpm_assigned_control(tables, preset->element, sources, 0x0b, FMPM_MOD_PRESSURE, false);
    int pressure = fmpm_part_control(preset->extra, sources, 3, FMPM_MOD_PRESSURE, base);
    uint8_t mode = preset->element[0x35c];
    if (mode != 0)
        pressure = floor_shift(fmpm_envelope_step(envelope, config, mode) * (pressure + 1), 7);
    return (uint8_t)clamp(floor_shift(pressure * (modulation + 1), 7), 0, 127);
}

uint8_t fmpm_amplitude_envelope_gain(uint8_t level, uint8_t depth_value)
{
    return (uint8_t)(127 - floor_shift((127 - level) * (depth_value + 1), 7));
}

static uint16_t level_word(const struct fmpm_modulation_tables *tables, unsigned index)
{
    const uint8_t *bytes = tables->level[index];
    return (uint16_t)((unsigned)bytes[0] * 256 + bytes[1]);
}

static int amplitude_key_scale(const struct fmpm_preset *preset,
                               const struct fmpm_envelope_tables *tables, uint8_t key)
{
    int exponent = (preset->extra[0x17] - key) * ((preset->extra[0x18] & 127) - 64) * 4;
    if (exponent <= 0)
        return 128;
    if (exponent > 0x3c00)
        return 0;
    return fmpm_attenuation(tables, (unsigned)exponent) >> 8;
}

int fmpm_amplitude_coefficient(const struct fmpm_preset *preset, const struct fmpm_preset_tables *presets,
                               const struct fmpm_envelope_tables *envelopes,
                               const struct fmpm_modulation_tables *tables, const uint8_t sources[128],
                               uint8_t event_key, uint8_t amplitude_gain, uint16_t *word)
{
    int16_t key_level;
    if (fmpm_preset_curve(preset, presets, 12, event_key, 0, &key_level) != 0)
        return -1;
    int amplitude = fmpm_assigned_control(tables, preset->element, sources, 0x13, FMPM_MOD_PRESSURE, false);
    unsigned shaped = (unsigned)clamp(floor_shift(amplitude * (amplitude_gain + 1), 7), 0, 127);
    int scaled = floor_shift(key_level * amplitude_key_scale(preset, envelopes, event_key), 7);
    *word = (uint16_t)floor_shift(level_word(tables, shaped) * scaled, 7);
    return 0;
}

static uint16_t driver_word(const struct fmpm_preset *preset,
                            const struct fmpm_envelope_tables *envelope_tables,
                            const struct fmpm_modulation_tables *tables, const uint8_t sources[128],
                            uint8_t pressure, int level)
{
    static const uint16_t startup[] = {0, 1024, 1536};
    if (preset->element[0x17b] != 1 && pressure <= 2)
        return startup[pressure];
    int assigned = fmpm_assigned_control(tables, preset->element, sources, 0x21, FMPM_MOD_OFFSET, false);
    int trim = fmpm_part_control(preset->extra, sources, 9, FMPM_MOD_OFFSET, assigned);
    int exponent = (55 - level) * 32 - trim * 16;
    return fmpm_attenuation(envelope_tables, exponent > 0 ? (unsigned)exponent : 0);
}

static uint16_t output_word(const struct fmpm_preset *preset,
                            const struct fmpm_modulation_tables *tables, const uint8_t sources[128],
                            struct fmpm_gain_context context)
{
    int value = 128;
    if (!fmpm_gain_after_insert(preset, context.part)) {
        if (context.master_volume == 0 || preset->part[0x0b] == 0)
            return 0;
        value = (context.master_volume + 1) * (preset->part[0x0b] + 1) >> 7;
        if (preset->element[0x0a] != 0 || context.expression_receive) {
            if (sources[11] == 0)
                return 0;
            value = (sources[11] + 1) * value >> 7;
        }
    }
    if (preset->header[9] == 0)
        return 0;
    value = (preset->header[9] + 1) * value >> 7;
    int bend = sources[98] * 128 + sources[99] - 8192;
    int32_t sum = sources[1] * ((preset->part[0x1f] & 127) - 64) +
                  sources[96] * ((preset->part[0x48] & 127) - 64) +
                  sources[preset->part[0x52] & 127] * ((preset->part[0x55] & 127) - 64) +
                  floor_shift(bend, 6) * ((preset->part[0x25] & 127) - 64);
    uint16_t bits = (uint16_t)sum;
    int32_t wrapped = bits <= INT16_MAX ? bits : (int32_t)bits - 65536;
    return level_word(tables, (unsigned)clamp(value + floor_shift(wrapped * 3, 8), 0, 127));
}

int fmpm_gain_coefficients(const struct fmpm_preset *preset,
                           const struct fmpm_preset_tables *preset_tables,
                           const struct fmpm_envelope_tables *envelope_tables,
                           const struct fmpm_modulation_tables *tables, const uint8_t sources[128],
                           struct fmpm_gain_context context,
                           struct fmpm_coefficient_write writes[FMPM_GAIN_WRITES])
{
    static const uint8_t slots[2][FMPM_GAIN_WRITES] = {
        {0x1d, 0xe5, 0xe7, 0x07, 0xa8, 0xf3},
        {0x1d, 0xd9, 0xdb, 0x07, 0xa7, 0xe5},
    };
    int mode = fmpm_preset_mode(preset);
    int16_t low, high, driver_level;
    uint16_t amplitude;
    if (mode < 0 ||
        fmpm_preset_curve(preset, preset_tables, 44, context.key, 0, &low) != 0 ||
        fmpm_preset_curve(preset, preset_tables, 43, context.key, 0, &high) != 0 ||
        fmpm_amplitude_coefficient(preset, preset_tables, envelope_tables, tables, sources,
                                    context.event_key, context.amplitude_gain, &amplitude) != 0 ||
        fmpm_preset_curve(preset, preset_tables, 20, context.key, 0, &driver_level) != 0)
        return -1;

    int low_cutoff = clamp(low + preset->part[0x6b] - 64, 0, 127);
    int high_cutoff = clamp(high - preset->part[0x6a] + 64, 0, 127);
    const uint16_t words[FMPM_GAIN_WRITES] = {
        (uint16_t)(context.pressure * 258),
        fmpm_attenuation(envelope_tables, (unsigned)(64 * (127 - low_cutoff))),
        fmpm_attenuation(envelope_tables, (unsigned)(68 * (127 - high_cutoff) + 384)),
        amplitude,
        driver_word(preset, envelope_tables, tables, sources, context.pressure, driver_level),
        output_word(preset, tables, sources, context),
    };
    for (unsigned i = 0; i < FMPM_GAIN_WRITES; ++i)
        writes[i] = (struct fmpm_coefficient_write){.slot = slots[mode][i], .word = words[i]};
    return 0;
}

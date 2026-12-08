#include "voice_control.h"
#include "fixed.h"
#include <limits.h>

_Static_assert(sizeof(struct fmpm_voice_tables) == 2652, "Packed voice table format");

enum scalar_shape {
    SHAPE_LINEAR, SHAPE_SIGNED_LINEAR, SHAPE_QUADRATIC, SHAPE_SIGNED_QUADRATIC, SHAPE_CUTOFF,
    SHAPE_REED_CUTOFF, SHAPE_REED_HIGHPASS, SHAPE_REED_GAIN, SHAPE_POLARITY, SHAPE_THROAT_AMOUNT,
    SHAPE_RESONANCE, SHAPE_NOISE_LEVEL, SHAPE_HE_HPF, SHAPE_OVERDRIVE, SHAPE_SOURCE_GAIN,
    SHAPE_THROAT_BALANCE, SHAPE_QUADRATIC_BIASED
};
enum scalar_source { SCALAR_ELEMENT, SCALAR_KEY, SCALAR_EVENT };
static const struct scalar_spec {
    uint8_t slots[2];
    uint16_t address;
    enum scalar_source source;
    enum scalar_shape shape;
    bool pipe_only;
} scalars[] = {
#include "voice_scalar_map.inc"
};

enum { SCALAR_COUNT = sizeof(scalars) / sizeof(scalars[0]) };
_Static_assert(SCALAR_COUNT + 17 == FMPM_VOICE_WRITES, "Voice bank slot count");

static uint16_t quadratic(const struct fmpm_modulation_tables *tables, int32_t value)
{
    return fmpm_be16(tables->level[fmpm_clamp(value, 0, 127)]);
}

/* Older firmware writers keep the mantissa for negative exponents. */
static uint16_t exponential(const struct fmpm_envelope_tables *tables, int32_t exponent)
{
    int16_t value = fmpm_narrow(exponent);
    if (value >= 0)
        return fmpm_attenuation(tables, (unsigned)value);
    return fmpm_be16(tables->attenuation[(uint16_t)value & 1023]);
}

/* The String resonator uses the interpolated logarithm at H8 027d04. */
static int resonator_log(const struct fmpm_resonator_tables *tables, unsigned length)
{
    const unsigned shift = (unsigned)__builtin_clz(length) - 17u;
    const unsigned fraction = (length << shift) & 0x3fffu;
    const unsigned index = fraction >> 6;
    const int a = fmpm_be16(tables->logarithm[index]);
    const int b = fmpm_be16(tables->logarithm[index + 1]);
    return a + ((b - a) * (int)(fraction & 63u) >> 6) - (int)(shift * 2048u);
}

void fmpm_string_resonator_config(struct fmpm_string_resonator *config, const uint8_t *element,
                                 const struct fmpm_voice_sources *tables,
                                 const struct fmpm_resonator_tables *resonator)
{
    /* H8 027290 calculates tap decay, cutoff and junction weights. */
    const uint8_t *raw = element + 0x315;
    const struct fmpm_envelope_tables *exp = tables->envelopes;
    const int decay = (127 - (raw[9] & 127)) * 160 - 0xa68c;
    const int cutoff = (127 - (raw[10] & 127)) * 64;
    const int coupling = fmpm_signed7(raw[11]);
    int length_log[4], sum_log = 0;
    unsigned sum_weight = 0;
    for (unsigned i = 0; i < 4; ++i) {
        unsigned delay = (raw[1 + i * 2] & 7u) * 128u + (raw[2 + i * 2] & 127u) + 1u;
        config->delay[i] = (uint16_t)delay;
        const int length = resonator_log(resonator, delay);
        length_log[i] = length;
        sum_log += length;
        const int decay_exponent = decay + length;
        config->decay[i] = decay_exponent > 0 ? 32767 : exponential(exp, exponential(exp, -decay_exponent / 2));
        const int junction = coupling < 0 ? (length - 32767) * -coupling : -length * coupling;
        config->weight[i] = exponential(exp, fmpm_floor_shift(junction, 7));
        sum_weight += config->weight[i];
    }
    const int mean = fmpm_floor_shift(sum_log, 2);
    const int normalize_log = resonator_log(resonator, sum_weight / 4u);
    const unsigned normalize = exponential(exp, fmpm_floor_shift(normalize_log - 0x6800, 1));
    sum_weight = 0;
    for (unsigned i = 0; i < 4; ++i) {
        const int low_exponent = cutoff + fmpm_floor_shift((length_log[i] - mean) * 0x4ccc, 16);
        const unsigned low = exponential(exp, low_exponent > 8128 ? 8192 : fmpm_clamp(low_exponent, 0, 8128));
        config->low_input[i] = (uint16_t)(config->decay[i] * low >> 15);
        config->low_pole[i] = (uint16_t)(32767u - low);
        config->weight[i] = (uint16_t)(config->weight[i] * normalize >> 15);
        sum_weight += config->weight[i];
    }
    /* The ROM distributes the remaining Q15 units in tap order. */
    int residual = 32768 - (int)sum_weight;
    int magnitude = residual < 0 ? -residual : residual;
    for (int i = 0; i < 4; ++i) {
        int units = (magnitude + 3 - i) / 4;
        config->weight[i] = (uint16_t)(config->weight[i] + (residual < 0 ? -units : units));
    }

    /* H8 0278d4 and 027de0 set excitation phase and output mix. */
    const int phase = fmpm_clamp(fmpm_signed7(raw[12]), -16, 16);
    const unsigned gain = quadratic(tables->modulation, raw[0]);
    config->phase[0] = (uint16_t)((phase < 0 ? (phase + 16) * 2048 : 32767) * gain >> 15);
    config->phase[1] = (uint16_t)((phase < 0 ? 32767 : (16 - phase) * 32767 / 16) * gain >> 15);
    config->wet = quadratic(tables->modulation, raw[13]);
    config->dry = quadratic(tables->modulation, raw[14]);
}

static uint16_t scalar_word(const struct fmpm_preset *preset, const struct fmpm_voice_sources *tables,
                            struct fmpm_voice_context context, const struct scalar_spec *spec, int32_t value)
{
    int32_t signed_value = spec->source == SCALAR_ELEMENT ? fmpm_signed7((uint8_t)value) : value;
    const struct fmpm_envelope_tables *exp = tables->envelopes;
    const struct fmpm_modulation_tables *mod = tables->modulation;
    switch (spec->shape) {
    case SHAPE_SOURCE_GAIN:
        return (uint16_t)fmpm_floor_shift(value * 258, preset->element[0x2a1] != 0 && preset->element[0x2a1] != 3);
    case SHAPE_NOISE_LEVEL:
        return preset->element[0x2a0] < 2 ? quadratic(mod, value) : 0;
    case SHAPE_HE_HPF:
        return exponential(exp, (127 - value) * 68 + 384);
    case SHAPE_OVERDRIVE:
        return exponential(exp, (63 - value) * 64);
    case SHAPE_RESONANCE: {
        int32_t offset = fmpm_offset(preset->part[0x19]);
        int32_t level = offset < 0 ? fmpm_clamp(value + 2 * offset, 0, INT16_MAX) : value;
        if (offset > 0 && level < 2 * offset - 16)
            level = 2 * offset - 16;
        return exponential(exp, level * 32);
    }
    case SHAPE_LINEAR:
        return (uint16_t)(value * 258);
    case SHAPE_THROAT_BALANCE:
        return (uint16_t)(fmpm_clamp((signed_value + 64) * 2, 0, 127) * 258);
    case SHAPE_SIGNED_LINEAR:
        return (uint16_t)(signed_value * (signed_value > 0 ? 516 : 512));
    case SHAPE_QUADRATIC:
    case SHAPE_QUADRATIC_BIASED:
        return quadratic(mod, value + (spec->shape == SHAPE_QUADRATIC_BIASED ? 64 : 0));
    case SHAPE_SIGNED_QUADRATIC:
        return value >= 0 ? quadratic(mod, value * 2) : (uint16_t)(0u - quadratic(mod, -value * 2 - 1));
    case SHAPE_CUTOFF:
        return exponential(exp, (127 - value) * 64);
    case SHAPE_REED_CUTOFF:
    case SHAPE_REED_HIGHPASS: {
        int32_t cutoff = fmpm_clamp(fmpm_narrow((127 - value) * 64 - context.embouchure), 0, INT16_MAX);
        return (uint16_t)(exponential(exp, cutoff) >> (spec->shape == SHAPE_REED_CUTOFF));
    }
    case SHAPE_REED_GAIN:
        return exponential(exp, (63 - value) * 32);
    case SHAPE_POLARITY:
        return value == 0 ? 32768 : 32767;
    case SHAPE_THROAT_AMOUNT:
        return (uint16_t)(value * 508);
    }
    return 0;
}

static void append(struct fmpm_voice_bank *bank, unsigned index, uint8_t slot, uint16_t word,
                    struct fmpm_coefficient_write *output, unsigned *count)
{
    uint64_t mask = UINT64_C(1) << index;
    if ((bank->valid & mask) != 0 && bank->previous[index] == word)
        return;
    bank->valid |= mask;
    bank->previous[index] = word;
    output[(*count)++] = (struct fmpm_coefficient_write){slot, word};
}

static int32_t controlled(const struct fmpm_preset *preset, const struct fmpm_modulation_tables *tables,
                           const uint8_t sources[128], unsigned source, unsigned extra,
                           enum fmpm_modulation_kind kind)
{
    int input = fmpm_assigned_control(tables, preset->element, sources, source, kind, false);
    return fmpm_part_control(preset->extra, sources, extra, kind, input);
}

int16_t fmpm_reed_position(const struct fmpm_preset *preset, const struct fmpm_modulation_tables *tables,
                           const uint8_t sources[128], int16_t vibrato_pitch, int16_t envelope_pitch)
{
    int32_t position = controlled(preset, tables, sources, 0x17, 5, FMPM_MOD_CENTERED);
    return (int16_t)fmpm_clamp(position + vibrato_pitch + envelope_pitch - 64, -64, 63);
}

static int prepare_reed_curves(struct fmpm_voice_bank *bank, const struct fmpm_preset *preset,
                               const struct fmpm_preset_tables *tables, uint8_t key)
{
    if (bank->cache_static_curves && bank->reed_curves_valid && bank->reed_key == key)
        return 0;
    bank->reed_curves_valid = false;
    if (fmpm_preset_curve(preset, tables, 40, key, 0, &bank->reed_bow) != 0 ||
        fmpm_preset_curve(preset, tables, 14, key, 0, &bank->reed_length) != 0)
        return -1;
    static const uint8_t groups[] = {23, 24, 25, 27};
    for (unsigned i = 0; i < sizeof groups; ++i) {
        int16_t low, high;
        if (fmpm_preset_curve(preset, tables, groups[i], key, 0, &low) != 0 ||
            fmpm_preset_curve(preset, tables, groups[i], key, 1, &high) != 0)
            return -1;
        bank->reed_mid[i] = (int16_t)fmpm_floor_shift(low + high, 1);
        bank->reed_slope[i] = (int16_t)fmpm_floor_shift(high - low, 1);
    }
    bank->reed_key = key;
    bank->reed_curves_valid = true;
    return 0;
}

static inline int32_t evaluate_reed(const struct fmpm_voice_bank *bank, unsigned i, int32_t position)
{
    return fmpm_narrow(bank->reed_mid[i] * 64 + bank->reed_slope[i] * position);
}

static int append_reed(struct fmpm_voice_bank *bank, unsigned mode, const struct fmpm_preset *preset,
                       const struct fmpm_voice_sources *tables, const uint8_t sources[128],
                       struct fmpm_voice_context context, struct fmpm_coefficient_write *output,
                       unsigned *count)
{
    int32_t position = fmpm_reed_position(preset, tables->modulation, sources, context.vibrato_pitch, context.envelope_pitch);
    int32_t amount = controlled(preset, tables->modulation, sources, 0x1d, 7, FMPM_MOD_PRESSURE);
    if (prepare_reed_curves(bank, preset, tables->presets, context.key))
        return -1;
    const int32_t opening = evaluate_reed(bank, 0, position);
    const int32_t split = evaluate_reed(bank, 1, position);
    const int32_t damping = evaluate_reed(bank, 2, position);
    const int32_t cutoff = evaluate_reed(bank, 3, position);

    int32_t bow_mix = fmpm_floor_shift((bank->reed_bow + 65) * controlled(preset, tables->modulation, sources, 0x31, 0x11, FMPM_MOD_PRESSURE), 7);
    int32_t decay = fmpm_floor_shift(controlled(preset, tables->modulation, sources, 0x39, 0x15, FMPM_MOD_PRESSURE), 1);
    uint16_t pipe = exponential(tables->envelopes, (190 - bank->reed_length - decay) * 64);
    int32_t level = fmpm_floor_shift(fmpm_clamp(split, 0, 8191), 4);
    int32_t balance = fmpm_signed7(preset->element[0x16f]);
    int32_t deficit = 127 - context.pressure;
    int32_t damping_exp = fmpm_floor_shift(fmpm_narrow(fmpm_narrow(deficit * preset->element[0x1a4] * 4) -
                                                        fmpm_clamp(damping, 0, 8191) + 8191), 1);
    uint16_t reed = (uint16_t)fmpm_floor_shift(exponential(tables->envelopes, damping_exp) * amount, 8);
    int32_t cutoff_exp = fmpm_clamp(fmpm_narrow(cutoff - fmpm_narrow(deficit * preset->element[0x1a5] * 4)), 0, 8191);
    int32_t loop_gain = fmpm_clamp(fmpm_floor_shift(fmpm_clamp(fmpm_signed16(context.driver_gain) * 4, 0, 32767) *
                      fmpm_clamp(fmpm_signed16(reed) * 4, 0, 32767), 15) * 4, 0, 32767);
    const uint16_t words[] = {
        (uint16_t)(bow_mix * 258), (uint16_t)((127 - bow_mix) * 258), pipe,
        preset->element[0x121] == 0 ? pipe : 32767,
        (uint16_t)fmpm_floor_shift(fmpm_clamp(opening, 0, 8191), 1),
        (uint16_t)fmpm_floor_shift(level * fmpm_floor_shift(balance + 65, 1), 3),
        (uint16_t)fmpm_floor_shift(level * fmpm_floor_shift(64 - balance, 1), 3),
        reed, fmpm_attenuation(tables->envelopes, (unsigned)(cutoff_exp >> 1)), (uint16_t)loop_gain,
    };
    static const uint8_t slots[2][10] = {
        {0x28, 0x2c, 0x37, 0x23, 0x2e, 0x57, 0x87, 0x8e, 0x79, 0x8a},
        {0x28, 0xb1, 0x37, 0x23, 0x2c, 0x5a, 0x8a, 0x91, 0x7a, 0x9e},
    };
    for (unsigned i = 0; i < sizeof(words) / sizeof(words[0]); ++i)
        append(bank, SCALAR_COUNT + i, slots[mode][i], words[i], output, count);
    return 0;
}

int fmpm_voice_writes(struct fmpm_voice_bank *bank, const struct fmpm_preset *preset,
                       const struct fmpm_voice_sources *tables, const uint8_t sources[128],
                       struct fmpm_voice_context context, bool note_on, bool include_reed,
                       struct fmpm_coefficient_write output[FMPM_VOICE_WRITES])
{
    int mode = fmpm_preset_mode(preset);
    unsigned noise_index = preset->element[0x5f];
    if (mode < 0 || noise_index >= sizeof(tables->voice->noise) / sizeof(tables->voice->noise[0]))
        return -1;
    if (bank->mode != mode)
        bank->valid = 0;
    bank->mode = (uint8_t)mode;
    unsigned count = 0;
    bool reuse_static = bank->cache_static_curves && bank->static_curves_valid && !note_on &&
        context.key == bank->cached_key && context.event_key == bank->cached_event_key;
    for (unsigned i = 0; i < SCALAR_COUNT; ++i) {
        const struct scalar_spec *spec = &scalars[i];
        if (mode == 0 && spec->pipe_only)
            continue;
        /* The synth invalidates this snapshot on patch and element
         * changes. The two reed shapes still consume live embouchure. */
        if (reuse_static && (bank->valid & (UINT64_C(1) << i)) &&
            spec->shape != SHAPE_REED_CUTOFF && spec->shape != SHAPE_REED_HIGHPASS &&
            (spec->shape != SHAPE_RESONANCE || bank->cached_resonance == preset->part[0x19]))
            continue;
        int32_t value = 0;
        if (spec->source == SCALAR_ELEMENT) {
            value = preset->element[spec->address];
        } else {
            int16_t curve;
            uint8_t key = spec->source == SCALAR_EVENT ? context.event_key : context.key;
            if (fmpm_preset_curve(preset, tables->presets, spec->address, key, 0, &curve) != 0)
                return -1;
            value = curve;
            if (note_on)
                bank->valid &= ~(UINT64_C(1) << i);
        }
        append(bank, i, spec->slots[mode], scalar_word(preset, tables, context, spec, value), output, &count);
    }

    bank->cached_key = context.key;
    bank->cached_event_key = context.event_key;
    bank->cached_resonance = preset->part[0x19];
    bank->static_curves_valid = true;

    if (note_on)
        bank->valid &= ~(UINT64_C(0x33) << (SCALAR_COUNT + 10));
    int16_t balance = 0;
    if (context.key >= preset->element[0x147] &&
        fmpm_preset_curve(preset, tables->presets, 16, context.key, 0, &balance) != 0)
        return -1;
    int32_t ratio = balance == 127 ? 32766 : fmpm_floor_shift(balance * (balance + 131), 7) * 129;
    append(bank, SCALAR_COUNT + 10, mode == 0 ? 0x4d : 0x4c, (uint16_t)(mode == 0 ? -ratio : 32767 - ratio), output, &count);
    append(bank, SCALAR_COUNT + 11, mode == 0 ? 0x4e : 0x4d, (uint16_t)(mode == 0 ? 32767 - ratio : -ratio), output, &count);
    const uint8_t *noise = tables->voice->noise[noise_index];
    append(bank, SCALAR_COUNT + 12, mode == 0 ? 0xc8 : 0xc0, fmpm_be16(noise), output, &count);
    append(bank, SCALAR_COUNT + 13, mode == 0 ? 0xc9 : 0xc1, fmpm_be16(noise + 2), output, &count);
    if (mode != 0) {
        int32_t gain = (127 - preset->element[0x2cc]) * 258;
        int32_t floor = fmpm_signed16(fmpm_be16(tables->voice->attenuation_floor[context.key]));
        unsigned modulation = preset->element[0x2c1];
        if (modulation > 5)
            return -1;
        append(bank, SCALAR_COUNT + 14, 0x49, fmpm_be16(tables->voice->frequency[context.key]), output, &count);
        append(bank, SCALAR_COUNT + 15, 0x2e, (uint16_t)(gain < floor ? floor : gain), output, &count);
        append(bank, SCALAR_COUNT + 16, 0xb7, modulation == 0 || modulation == 3 ? 32767 : 16384, output, &count);
    }
    if (include_reed && append_reed(bank, (unsigned)mode, preset, tables, sources, context, output, &count) != 0)
        return -1;
    return (int)count;
}

int fmpm_setup_writes(const struct fmpm_preset *preset, const struct fmpm_voice_sources *tables,
                      struct fmpm_coefficient_write output[FMPM_SETUP_WRITES])
{
    static const uint8_t slots[2][FMPM_SETUP_WRITES] = {
        {0xd8, 0xd9, 0xda, 0xdb, 0xdc, 0xc7, 0x09, 0xf2, 0xf1},
        {0xcd, 0xce, 0xcf, 0xd0, 0xd1, 0xbf, 0x09, 0xe4, 0xe3},
    };
    int mode = fmpm_preset_mode(preset);
    if (mode < 0)
        return -1;
    int32_t balance = fmpm_signed7(preset->element[0x2f0]);
    uint16_t wet = (uint16_t)(fmpm_clamp(2 * (balance + 64), 0, 127) * 258);
    uint16_t dry = (uint16_t)(fmpm_clamp(2 * (64 - balance - fmpm_floor_shift(balance, 5)), 0, 127) * 258);
    int32_t headroom = (8 - fmpm_signed7(preset->element[0x304])) * 256 - 1;
    uint16_t words[FMPM_SETUP_WRITES] = {
        0, 0, 0, dry, 0, quadratic(tables->modulation, preset->element[0x2e0]),
        (uint16_t)(quadratic(tables->modulation, preset->element[0x2f1]) >> 4), 0,
        fmpm_attenuation(tables->envelopes, headroom > 0 ? (unsigned)headroom : 0),
    };
    unsigned topology = preset->element[0x2df];
    if (topology >= 3)
        words[0] = words[4] = wet;
    else
        words[2 - topology] = wet;
    for (unsigned i = 0; i < FMPM_SETUP_WRITES; ++i)
        output[i] = (struct fmpm_coefficient_write){slots[mode][i], words[i]};
    return FMPM_SETUP_WRITES;
}

uint16_t fmpm_log_period(const struct fmpm_voice_tables *tables, uint16_t value)
{
    unsigned zeros = 17;
    if (value != 0) {
#if defined(__GNUC__) && UINT_MAX == UINT32_MAX
        zeros = (unsigned)__builtin_clz((unsigned)value) - 16;
#else
        zeros = 0;
        for (uint16_t bit = 0x8000; (value & bit) == 0; bit >>= 1)
            ++zeros;
#endif
    }
    uint32_t word = zeros < 6 ? (uint32_t)value >> (5 - zeros) : (uint32_t)value << (zeros - 5);
    return (uint16_t)(fmpm_be16(tables->log_period[word & 1023]) | (zeros << 10));
}

static int32_t signed_quadratic(int32_t level)
{
    uint16_t magnitude = (uint16_t)((level < 0 ? -level : level) * (131 + (level < 0 ? -level : level)));
    int32_t result = fmpm_signed8((uint8_t)(magnitude >> 8));
    return level < 0 ? -result : result;
}

int fmpm_excitation_writes(const struct fmpm_preset *preset, const struct fmpm_voice_sources *tables,
                           uint8_t key, uint8_t velocity, int16_t embouchure, int16_t fine,
                           struct fmpm_coefficient_write output[4])
{
    static const uint8_t slots[2][4] = {{0x58, 0xa7, 0x40, 0x31}, {0x5b, 0xa6, 0x3d, 0x2f}};
    int mode = fmpm_preset_mode(preset);
    int16_t pipe, reed, lpf, width;
    if (mode < 0 || fmpm_preset_curve(preset, tables->presets, 30, key, 0, &pipe) != 0 ||
        fmpm_preset_curve(preset, tables->presets, 31, key, 0, &reed) != 0 ||
        fmpm_preset_curve(preset, tables->presets, 32, key, 0, &lpf) != 0 ||
        fmpm_preset_curve(preset, tables->presets, 33, key, 0, &width) != 0)
        return -1;
    int32_t exponent = fmpm_narrow((127 - lpf) * 64 + preset->element[0x297] * (127 - velocity) * 3);
    int32_t scale = fmpm_floor_shift(fmpm_narrow(2032 - preset->element[0x296] * (127 - velocity)), 4);
    int32_t sensitivity = fmpm_signed7(preset->element[0x298]);
    int32_t change = fmpm_floor_shift(fmpm_narrow((sensitivity > 0 ? 127 - width : width) *
                                                   (sensitivity < 0 ? -sensitivity : sensitivity)), 4);
    int32_t adjustment = fmpm_floor_shift(fmpm_narrow(change * (velocity + 1)), 7);
    int32_t pulse = sensitivity > 0 ? width + adjustment : width - adjustment;
    uint16_t frequency = fmpm_be16(tables->voice->frequency[key]);
    int32_t log = fmpm_signed16((uint16_t)(fmpm_log_period(tables->voice, frequency) - 1024));
    int32_t pitch = fmpm_clamp(fmpm_narrow(log + embouchure + fine), 0, INT16_MAX);
    uint16_t words[4] = {
        preset->element[0x2a0] >= 2 ? (uint16_t)(signed_quadratic(reed) * scale) : 0,
        (uint16_t)(signed_quadratic(pipe) * scale),
        fmpm_attenuation(tables->envelopes, exponent > 0 ? (unsigned)exponent : 0),
        (uint16_t)fmpm_floor_shift(pulse * fmpm_attenuation(tables->envelopes, (unsigned)pitch), 7),
    };
    for (unsigned i = 0; i < 4; ++i)
        output[i] = (struct fmpm_coefficient_write){slots[mode][i], words[i]};
    return 4;
}

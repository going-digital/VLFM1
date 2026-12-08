#include "voice_motion.h"
#include "fixed.h"

_Static_assert(sizeof(struct fmpm_motion_tables) == 256, "Packed growl table format");

static uint32_t period_q31(const struct fmpm_envelope_tables *tables, unsigned exponent)
{
    if (exponent == 0)
        return 0x7fffffffu;
    unsigned shift = exponent >> 10;
    return shift >= 32 ? 0 : ((uint32_t)fmpm_be16(tables->attenuation[exponent & 1023]) << 16) >> shift;
}

static uint16_t period_ratio(const struct fmpm_voice_sources *tables, int32_t length, int32_t period)
{
    uint16_t difference = (uint16_t)(fmpm_log_period(tables->voice, (uint16_t)(length - 32)) -
                                     fmpm_log_period(tables->voice, (uint16_t)(period - 128)));
    return fmpm_attenuation(tables->envelopes, difference);
}

static void waveguide_write(struct fmpm_waveguide_bank *bank, unsigned index, unsigned slot, uint16_t word,
                            struct fmpm_coefficient_write *output, unsigned *count)
{
    uint8_t mask = (uint8_t)(1u << index);
    if ((bank->valid & mask) != 0 && bank->previous[index] == word)
        return;
    bank->valid |= mask;
    bank->previous[index] = word;
    output[(*count)++] = (struct fmpm_coefficient_write){(uint8_t)slot, word};
}

int fmpm_waveguide_writes(struct fmpm_waveguide_bank *bank, const struct fmpm_preset *preset,
                           const struct fmpm_voice_sources *tables, uint8_t key, uint8_t event_key,
                           struct fmpm_pitch_base base, unsigned lane, struct fmpm_coefficient_write output[4])
{
    int mode = fmpm_preset_mode(preset);
    unsigned pickup = preset->element[0xcb];
    int16_t level, location = 0, raw_length;
    if (mode < 0 || lane > 1 ||
        fmpm_preset_curve(preset, tables->presets, 10, event_key, 0, &level) != 0 ||
        (pickup != 0 && fmpm_preset_curve(preset, tables->presets, 11, key, 0, &location) != 0) ||
        fmpm_preset_curve(preset, tables->presets, 13, key, 0, &raw_length) != 0)
        return -1;

    if (bank->mode != mode)
        bank->valid = 0;
    bank->mode = (uint8_t)mode;
    unsigned count = 0;
    uint16_t gain = fmpm_be16(tables->modulation->level[fmpm_clamp(level, 0, 127)]);
    if ((preset->element[0xca] == 1) != (pickup != 0))
        gain = (uint16_t)(0u - gain);
    waveguide_write(bank, 0, mode == 0 ? 0xb1 : 0xb3, pickup != 0 ? gain : 0, output, &count);
    waveguide_write(bank, 1, mode == 0 ? 0xb3 : 0xb5, pickup == 0 ? gain : 0, output, &count);

    if (pickup != 0) {
        int32_t length;
        if (pickup == 2 || pickup == 4)
            length = fmpm_floor_shift(base.period * location, 7);
        else if (location < 16)
            length = location * 2;
        else
            length = (int32_t)(period_q31(tables->envelopes, (unsigned)((127 - location) * 101)) >> 15);
        uint16_t ratio = length < 32 ? 0 : length > base.period - 128 ? 32767 : period_ratio(tables, length, base.period);
        unsigned slot = mode == 0 ? (lane == 0 ? 0x3au : 0x47u) : 0x6bu + lane;
        waveguide_write(bank, 2 + lane, slot, ratio, output, &count);
    }

    int32_t value = raw_length & 255;
    int32_t exponent = fmpm_narrow((255 - value) * 64 + base.fine);
    int32_t length = preset->element[0xee] == 1 ? fmpm_floor_shift(base.period * value, 9) :
                     fmpm_attenuation(tables->envelopes, exponent > 0 ? (unsigned)exponent : 0);
    uint16_t ratio = length < 32 ? 0 : length > fmpm_floor_shift(base.period, 1) - 64 ? 16384 :
                     (uint16_t)fmpm_clamp(period_ratio(tables, length, base.period), 0, 16383);
    waveguide_write(bank, 4 + lane, 4 + 4 * lane, ratio, output, &count);
    return (int)count;
}

static int32_t invert(int32_t value)
{
    return value == 0 ? 0x40000000 : INT32_C(0x3fffffff) / value;
}

static uint16_t child_step(struct fmpm_child_reed *state)
{
    if (!state->active || state->committed == state->target)
        return (uint16_t)state->target;
    int32_t delta = fmpm_signed32((uint32_t)state->reciprocal_target - (uint32_t)state->reciprocal);
    int32_t magnitude = delta < 0 ? fmpm_signed32(0u - (uint32_t)delta) : delta;
    bool wide = magnitude > 16383;
    uint32_t product = (uint32_t)(wide ? fmpm_floor_shift(delta, 8) : delta) * (uint32_t)state->rate;
    int32_t change = fmpm_floor_shift(fmpm_signed32(product), wide ? 7u : 15u);
    state->reciprocal = fmpm_wrap_add(state->reciprocal, change);
    int32_t coefficient = invert(state->reciprocal);
    int32_t mask = (state->target & 0x7000) != 0 ? 0x7ff0 : (state->target & 0x0c00) != 0 ? 0x7ff8 : 0x7ffc;
    state->committed = (coefficient & mask) == (state->target & mask) ? state->target : coefficient;
    return (uint16_t)state->committed;
}

int fmpm_child_writes(struct fmpm_child_reed *state, const struct fmpm_preset *preset,
                       const struct fmpm_voice_sources *tables, uint8_t key, int16_t fine,
                       int16_t position, int16_t embouchure, uint8_t glide,
                       struct fmpm_coefficient_write output[2])
{
    int mode = fmpm_preset_mode(preset);
    if (mode < 0)
        return -1;
    uint8_t slot = mode == 0 ? 0x7f : 0x82;
    uint8_t threshold = preset->element[0x18b];
    if (!state->time_valid || state->time != glide) {
        if (glide >= threshold)
            state->rate = (int16_t)fmpm_attenuation(tables->envelopes, glide * 64u + 285u);
        state->active = glide != 0 && glide >= threshold;
        state->time = glide;
        state->time_valid = true;
    }

    unsigned count = 0;
    if (!state->inputs_valid || state->position != position || state->embouchure != embouchure ||
        state->active != state->previous_active) {
        int16_t low, high;
        if (fmpm_preset_curve(preset, tables->presets, 26, key, 0, &low) != 0 ||
            fmpm_preset_curve(preset, tables->presets, 26, key, 1, &high) != 0)
            return -1;
        bool pitch_mode = preset->element[0x18a] == 1;
        bool wide = preset->element[0x1f4] != 0;
        int32_t midpoint = fmpm_floor_shift(fmpm_narrow(low + high), 1);
        int32_t slope = fmpm_floor_shift(fmpm_narrow(high - low), 1);
        int32_t modulation = fmpm_floor_shift(fmpm_narrow(position * slope), pitch_mode ? (wide ? 4u : 2u) : (wide ? 3u : 1u));
        int32_t center = fmpm_narrow(midpoint * (pitch_mode ? (wide ? 4 : 16) : (wide ? 8 : 32)));
        int32_t exponent = pitch_mode ? fmpm_narrow(4092 - (key - 69) * 85 - embouchure - fine - modulation - center) :
                           fmpm_narrow(8191 - fmpm_clamp(fmpm_narrow(modulation + center + embouchure), 0, 8191) - fine);
        state->target = (int16_t)fmpm_attenuation(tables->envelopes, exponent < 0 ? 0 : (unsigned)exponent);
        state->reciprocal_target = invert(state->target);
        state->position = position;
        state->embouchure = embouchure;
        state->inputs_valid = true;
        state->previous_active = state->active;
        if (!state->active) {
            state->committed = state->target;
            state->reciprocal = state->reciprocal_target;
            output[count++] = (struct fmpm_coefficient_write){slot, (uint16_t)state->target};
        }
    }
    output[count++] = (struct fmpm_coefficient_write){slot, child_step(state)};
    return (int)count;
}

static int32_t assigned(const struct fmpm_preset *preset, const struct fmpm_modulation_tables *tables,
                         const uint8_t sources[128], unsigned source, unsigned modifier, enum fmpm_modulation_kind kind)
{
    return fmpm_part_control(preset->extra, sources, modifier, kind,
                             fmpm_assigned_control(tables, preset->element, sources, source, kind, false));
}

static int32_t threshold_shape(int32_t offset, int32_t amount)
{
    int32_t level = offset < 0 ? amount - offset : amount + offset;
    if (level < 127 || (offset < 0 && level == 127))
        return 0;
    int32_t tail = fmpm_narrow(2 * (254 - level) * (256 - level));
    return fmpm_narrow(offset < 0 ? tail - 32768 : 32767 - tail);
}

int32_t fmpm_throat_period(const struct fmpm_preset *preset, const struct fmpm_voice_sources *tables,
                           uint8_t key, struct fmpm_pitch_base base)
{
    int16_t value;
    if (fmpm_preset_curve(preset, tables->presets, 3, key, 0, &value) != 0)
        return -1;
    bool pitch_mode = preset->element[0x63] == 1;
    int32_t exponent = fmpm_narrow(pitch_mode ? value * 16 + 2048 + fmpm_log_period(tables->voice, (uint16_t)base.period) :
                                   value * 64 + base.fine);
    uint32_t period = period_q31(tables->envelopes, exponent < 0 ? 0 : (unsigned)exponent) >> (pitch_mode ? 13 : 15);
    return period < 32 ? 32 : (int32_t)period;
}

static bool changed(struct fmpm_motion_bank *bank, unsigned index, int32_t amount)
{
    uint8_t mask = (uint8_t)(1u << index);
    if ((bank->valid & mask) != 0 && bank->previous[index] == amount)
        return false;
    bank->valid |= mask;
    bank->previous[index] = (int16_t)amount;
    return true;
}

int fmpm_motion_writes(struct fmpm_motion_bank *bank, const struct fmpm_preset *preset,
                        const struct fmpm_voice_sources *tables, const struct fmpm_motion_tables *motion,
                        const uint8_t sources[128], uint8_t key, uint8_t pressure, bool gate, bool note_on,
                        struct fmpm_coefficient_write output[7])
{
    int mode = fmpm_preset_mode(preset);
    if (mode < 0)
        return -1;
    unsigned count = 0;
    if (!note_on) {
        int32_t growl = assigned(preset, tables->modulation, sources, 0x29, 0x0d, FMPM_MOD_OFFSET);
        if (changed(bank, 0, growl)) {
            int16_t speed;
            if (fmpm_preset_curve(preset, tables->presets, 61, key, 0, &speed) != 0 || speed < 0 || speed > 127)
                return -1;
            int32_t depth = fmpm_narrow((preset->element[0x39a] + 1) * growl);
            int32_t bias_value = fmpm_signed8((uint8_t)((preset->element[0x39b] & 1) * 128 + (preset->element[0x39c] & 127)));
            int32_t bias = fmpm_narrow(fmpm_floor_shift(bias_value * depth, 7));
            output[count++] = (struct fmpm_coefficient_write){mode == 0 ? 0xc4 : 0xbd, (uint16_t)(bias + 16384)};
            output[count++] = (struct fmpm_coefficient_write){mode == 0 ? 0x8d : 0x90, fmpm_be16(motion->growl_speed[speed])};
            output[count++] = (struct fmpm_coefficient_write){mode == 0 ? 0xde : 0xd2, (uint16_t)depth};
        }
    }
    int32_t balance = assigned(preset, tables->modulation, sources, 0x25, 0x0b, FMPM_MOD_OFFSET);
    if (changed(bank, 1, balance)) {
        int32_t pan = fmpm_signed7(preset->element[0x62]);
        int32_t gain = fmpm_clamp(2 * (64 - pan - fmpm_floor_shift(pan, 5)), 0, 127);
        output[count++] = (struct fmpm_coefficient_write){mode == 0 ? 0x45 : 0x44, (uint16_t)(gain * balance * 2)};
    }
    int32_t amount = assigned(preset, tables->modulation, sources, 0x2d, 0x0f, FMPM_MOD_OFFSET);
    if (mode != 0 && (changed(bank, 2, amount) || (bank->valid & 16) == 0 || bank->pressure != pressure)) {
        int16_t intensity;
        if (fmpm_preset_curve(preset, tables->presets, 4, key, 0, &intensity) != 0)
            return -1;
        if (pressure <= 2 && amount > pressure)
            amount = pressure;
        int32_t shaped = threshold_shape(intensity, amount);
        uint16_t word = (uint16_t)fmpm_floor_shift(shaped * (32767 - fmpm_floor_shift(bank->throat_period, 7)), 15);
        output[count++] = (struct fmpm_coefficient_write){0x56, word};
    }
    int32_t decay = assigned(preset, tables->modulation, sources, 0x35, 0x13, FMPM_MOD_PRESSURE);
    if (changed(bank, 3, decay)) {
        int16_t offset;
        if (fmpm_preset_curve(preset, tables->presets, 15, key, gate, &offset) != 0)
            return -1;
        int32_t gain = 32767 - (fmpm_attenuation(tables->envelopes, key * 85u) >> 7);
        uint16_t word = (uint16_t)fmpm_floor_shift(threshold_shape(-offset, decay) * gain, 15);
        output[count++] = (struct fmpm_coefficient_write){0x3b, word};
        output[count++] = (struct fmpm_coefficient_write){0x27, word};
    }
    if (!note_on) {
        bank->pressure = pressure;
        bank->valid |= 16;
    }
    return (int)count;
}

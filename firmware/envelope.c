#include "envelope.h"

_Static_assert(sizeof(struct fmpm_envelope_tables) == 2304, "Packed envelope table format");

static uint16_t big_endian(const uint8_t word[2])
{
    return (uint16_t)((unsigned)word[0] * 256 + word[1]);
}

uint16_t fmpm_attenuation(const struct fmpm_envelope_tables *tables, unsigned exponent)
{
    unsigned shift = exponent >> 10;
    if (exponent == 0)
        return 32767;
    if (shift >= 16)
        return 0;
    return (uint16_t)(big_endian(tables->attenuation[exponent & 1023]) >> shift);
}

/* Floor division implements an arithmetic shift on every C target. */
static int32_t shift_down(int32_t value, unsigned bits)
{
    int32_t divisor = INT32_C(1) << bits;
    return value / divisor - (value < 0 && value % divisor != 0);
}

static int32_t from_twos_complement(uint32_t bits)
{
    if (bits <= INT32_MAX)
        return (int32_t)bits;
    return -1 - (int32_t)~bits;
}

static int32_t quadratic_level(int32_t level)
{
    return level * (level + 131) * 32768;
}

static int32_t amplitude_sustain(int32_t level)
{
    return level * 258 * 32768;
}

int fmpm_envelope_legato_targets(const struct fmpm_preset *preset,
                                 const struct fmpm_preset_tables *tables, uint8_t key,
                                 struct fmpm_envelope_config *pressure,
                                 struct fmpm_envelope_config *amplitude)
{
    int16_t pressure_level, amplitude_level;
    /* 02D02E refreshes both sustain levels from the model key. */
    if (fmpm_preset_curve(preset, tables, 49, key, 0, &pressure_level) != 0 ||
        fmpm_preset_curve(preset, tables, 66, key, 0, &amplitude_level) != 0)
        return -1;
    pressure->targets[2] = quadratic_level(pressure_level);
    amplitude->targets[2] = amplitude_sustain(amplitude_level);
    return 0;
}

int16_t fmpm_envelope_rate(const struct fmpm_envelope_tables *tables, int32_t exponent,
                           int32_t offset, unsigned stage)
{
    if (stage == 2)
        exponent += offset * (offset < 0 ? 64 : 112);
    else if (offset <= 0)
        exponent += offset * 128;
    else {
        uint16_t bits = big_endian(stage == 3 ? tables->release_floor[offset] : tables->attack_floor[offset]);
        int32_t floor = bits <= INT16_MAX ? bits : (int32_t)bits - 65536;
        if (exponent < floor)
            exponent = floor;
    }

    unsigned bounded = exponent < 0 ? 0u : exponent > 0x3800 ? 0x3800u : (unsigned)exponent;
    return (int16_t)fmpm_attenuation(tables, bounded);
}

int fmpm_envelope_configure(const struct fmpm_preset *preset,
                            const struct fmpm_preset_tables *preset_tables,
                            const struct fmpm_envelope_tables *tables,
                            uint8_t key, uint8_t velocity, bool pressure,
                            struct fmpm_envelope_config *config)
{
    unsigned first_group = pressure ? 45u : 62u;
    int32_t level_sensitivity = preset->element[pressure ? 0x324 : 0x3a2];
    int32_t rate_sensitivity = preset->element[pressure ? 0x325 : 0x3a3];
    bool held = pressure && preset->element[0x35c] == 2;
    int16_t values[6];
    for (unsigned i = 0; i < 6; ++i) {
        if (fmpm_preset_curve(preset, preset_tables, first_group + i, key, 0, &values[i]) != 0)
            return -1;
    }

    int32_t sustain = values[4];
    int32_t sensitivity = shift_down(2032 - (127 - velocity) * level_sensitivity, 4);
    int32_t first = values[1];
    if (first > sustain)
        first = sustain + shift_down((first - sustain) * sensitivity, 7);
    int32_t peak = sustain + shift_down((127 - sustain) * sensitivity, 7);
    static const uint8_t rate_indices[] = {0, 2, 3, 5};
    static const uint8_t part_indices[] = {0x1a, 0x1a, 0x1b, 0x1c};
    for (unsigned stage = 0; stage < 4; ++stage) {
        int32_t velocity_offset = stage < 2 ? (127 - velocity) * rate_sensitivity * 3 : 0;
        int32_t exponent = 96 * (127 - values[rate_indices[stage]]) + velocity_offset - 1024;
        config->rate_exponents[stage] = exponent;
        config->rates[stage] = fmpm_envelope_rate(tables, exponent, (preset->part[part_indices[stage]] & 127) - 64, stage);
    }

    config->targets[0] = 0x653f1b3b;
    config->targets[1] = held ? 0x3fffffff : 0x653f1b3b;
    config->targets[2] = pressure ? quadratic_level(sustain) : amplitude_sustain(sustain);
    config->targets[3] = 0;
    config->thresholds[0] = quadratic_level(held ? values[1] : first);
    config->thresholds[1] = held ? FMPM_ENVELOPE_MAX : quadratic_level(peak);
    config->thresholds[2] = config->thresholds[3] = FMPM_ENVELOPE_MAX;
    return 0;
}

void fmpm_envelope_retime(const struct fmpm_envelope_tables *tables,
                          struct fmpm_envelope_config *config, int32_t offset, bool release)
{
    /* 02D22C recalculates attack and release from their note-on exponents. */
    if (release) {
        config->rates[3] = fmpm_envelope_rate(tables, config->rate_exponents[3], offset, 3);
    } else {
        config->rates[0] = fmpm_envelope_rate(tables, config->rate_exponents[0], offset, 0);
        config->rates[1] = fmpm_envelope_rate(tables, config->rate_exponents[1], offset, 1);
    }
}

uint8_t fmpm_envelope_step(struct fmpm_envelope *envelope,
                          const struct fmpm_envelope_config *config, uint8_t mode)
{
    unsigned stage = envelope->stage;
    if (mode == 2 && stage == 2) {
        envelope->level = FMPM_ENVELOPE_MAX;
        return 127;
    }

    int32_t difference = from_twos_complement((uint32_t)config->targets[stage] - (uint32_t)envelope->level);
    int32_t change = shift_down(difference, 15) * config->rates[stage];
    int32_t level = from_twos_complement((uint32_t)envelope->level + (uint32_t)change);
    if (level >= config->thresholds[stage]) {
        level = config->thresholds[stage];
        if (stage < 2)
            ++envelope->stage;
    }
    envelope->level = level < 0 ? 0 : level > FMPM_ENVELOPE_MAX ? FMPM_ENVELOPE_MAX : level;
    return (uint8_t)(envelope->level / (INT32_C(1) << 23));
}

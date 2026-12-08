#ifndef FMPM_CONTROL_MATH_H
#define FMPM_CONTROL_MATH_H

#include "coefficients.h"

enum fmpm_modulation_kind {
    FMPM_MOD_PRESSURE, FMPM_MOD_CENTERED, FMPM_MOD_AMOUNT, FMPM_MOD_OFFSET
};

struct fmpm_modulation_tables {
    uint8_t level[128][2];
    uint8_t shape[128];
};

static inline uint8_t fmpm_softened_velocity(uint8_t value)
{
    return value > 32 ? value - 32 : 1;
}

/* H8 02D124 uses this bias for a positive filter envelope depth. */
static inline uint8_t fmpm_amplitude_velocity(const uint8_t *element, uint8_t velocity, bool soft_pedal)
{
    if (soft_pedal && !(element[0x3c3] & 1) && (element[0x3c4] & 127))
        return fmpm_softened_velocity(velocity);
    return velocity;
}

int fmpm_assigned_control(const struct fmpm_modulation_tables *tables, const uint8_t *element,
                          const uint8_t sources[128], unsigned offset,
                          enum fmpm_modulation_kind kind, bool velocity_bias);
int fmpm_part_control(const uint8_t *extra, const uint8_t sources[128], unsigned offset,
                      enum fmpm_modulation_kind kind, int input);
uint8_t fmpm_amplitude_envelope_gain(uint8_t level, uint8_t depth);
int fmpm_amplitude_coefficient(const struct fmpm_preset *preset, const struct fmpm_preset_tables *presets,
                               const struct fmpm_envelope_tables *envelopes,
                               const struct fmpm_modulation_tables *tables, const uint8_t sources[128],
                               uint8_t event_key, uint8_t amplitude_gain, uint16_t *word);
uint8_t fmpm_pressure_level(const struct fmpm_preset *preset,
                            const struct fmpm_modulation_tables *tables, const uint8_t sources[128],
                            struct fmpm_envelope *envelope, const struct fmpm_envelope_config *config,
                            uint8_t modulation);

struct fmpm_gain_context {
    uint8_t key, event_key, amplitude_gain, pressure;
    uint8_t master_volume, part;
    bool expression_receive;
};

/* Native inserts receive the voice before the master and part faders. */
static inline bool fmpm_gain_after_insert(const struct fmpm_preset *preset, uint8_t part)
{
    return preset->effects[92] == part ||
           (preset->effects[67] == 0 && preset->effects[68] == part);
}

enum { FMPM_GAIN_WRITES = 6 };
int fmpm_gain_coefficients(const struct fmpm_preset *preset,
                           const struct fmpm_preset_tables *preset_tables,
                           const struct fmpm_envelope_tables *envelope_tables,
                           const struct fmpm_modulation_tables *tables, const uint8_t sources[128],
                           struct fmpm_gain_context context,
                           struct fmpm_coefficient_write writes[FMPM_GAIN_WRITES]);

#endif

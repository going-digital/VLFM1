#ifndef FMPM_ENVELOPE_H
#define FMPM_ENVELOPE_H

#include "preset.h"
#include <stdbool.h>

enum { FMPM_ENVELOPE_MAX = 0x3fff8000 };

struct fmpm_envelope_tables {
    uint8_t attenuation[1024][2];
    uint8_t attack_floor[64][2];
    uint8_t release_floor[64][2];
};

struct fmpm_envelope_config {
    int16_t rates[4];
    int32_t targets[4], thresholds[4];
    int32_t rate_exponents[4];
};

struct fmpm_envelope {
    int32_t level;
    uint8_t stage;
};

uint16_t fmpm_attenuation(const struct fmpm_envelope_tables *tables, unsigned exponent);
int16_t fmpm_envelope_rate(const struct fmpm_envelope_tables *tables, int32_t exponent,
                           int32_t offset, unsigned stage);
int fmpm_envelope_configure(const struct fmpm_preset *preset,
                            const struct fmpm_preset_tables *preset_tables,
                            const struct fmpm_envelope_tables *tables,
                            uint8_t key, uint8_t velocity, bool pressure,
                            struct fmpm_envelope_config *config);
int fmpm_envelope_legato_targets(const struct fmpm_preset *preset,
                                 const struct fmpm_preset_tables *tables, uint8_t key,
                                 struct fmpm_envelope_config *pressure,
                                 struct fmpm_envelope_config *amplitude);
void fmpm_envelope_retime(const struct fmpm_envelope_tables *tables,
                          struct fmpm_envelope_config *config, int32_t offset, bool release);
uint8_t fmpm_envelope_step(struct fmpm_envelope *envelope,
                          const struct fmpm_envelope_config *config, uint8_t mode);

#endif

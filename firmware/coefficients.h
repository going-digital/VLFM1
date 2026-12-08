#ifndef FMPM_COEFFICIENTS_H
#define FMPM_COEFFICIENTS_H

#include "dsp.h"
#include "envelope.h"

struct fmpm_coefficient_write {
    uint8_t slot;
    uint16_t word;
};

struct fmpm_coefficient_tables {
    uint8_t image[3][256][2];
    uint8_t eq_pole[128][4];
    uint8_t eq_gain[128][2];
    uint8_t eq_reciprocal[0x3800];
};

struct fmpm_eq_settings {
    uint8_t frequency, resonance, gain;
};

int fmpm_coefficient_parameter(unsigned mode, uint8_t slot);
int fmpm_coefficients_init(struct fmpm_dsp *voice, const struct fmpm_coefficient_tables *tables, bool new_image);
/* Validate the complete batch before mutating either parameter bank. */
int fmpm_coefficients_deliver(struct fmpm_dsp *voice, const struct fmpm_coefficient_write *writes, size_t count);

struct fmpm_eq_settings fmpm_eq_settings(const struct fmpm_preset *preset, unsigned band);
void fmpm_eq_generate(const struct fmpm_coefficient_tables *tables,
                      const struct fmpm_envelope_tables *envelope_tables,
                      struct fmpm_eq_settings settings, uint32_t coefficients[5]);
int fmpm_dsp_write_eq(struct fmpm_dsp *voice, unsigned band, const uint32_t coefficients[5]);
int fmpm_eq_writes(unsigned mode, unsigned band, const uint32_t coefficients[5],
                   struct fmpm_coefficient_write writes[10]);

#endif

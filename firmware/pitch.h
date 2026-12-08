#ifndef FMPM_PITCH_H
#define FMPM_PITCH_H

#include "modulation.h"

uint8_t fmpm_wx_lip_step(uint8_t current, uint8_t target);
uint16_t fmpm_wx_lip_bend(uint8_t position);

struct fmpm_pitch_tables {
    /* The length curve indexes a 128-word row. */
    uint8_t compensation[49][128][2];
};

struct fmpm_pitch_base { int32_t period; int16_t fine; };
struct fmpm_pitch_delay {
    int32_t argument;
    int16_t embouchure, compensation;
    uint16_t fraction, coarse;
};

struct fmpm_pitch_base fmpm_pitch_base(const struct fmpm_preset *preset,
                                       const struct fmpm_envelope_tables *tables,
                                       uint8_t key, int16_t detune);
int16_t fmpm_pitch_embouchure(const struct fmpm_preset *preset, const uint8_t sources[128]);
int16_t fmpm_sampled_embouchure(const struct fmpm_preset *preset, struct fmpm_modulation_sources sources);
int fmpm_primary_delay(const struct fmpm_preset *preset,
                        const struct fmpm_preset_tables *preset_tables,
                        const struct fmpm_envelope_tables *envelope_tables,
                        const struct fmpm_pitch_tables *pitch_tables,
                        uint8_t key, struct fmpm_pitch_base base,
                        int16_t controller_embouchure, uint8_t pressure,
                        int16_t vibrato_embouchure, int16_t envelope_embouchure,
                        struct fmpm_pitch_delay *delay);

#endif

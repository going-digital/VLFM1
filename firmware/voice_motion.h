#ifndef FMPM_VOICE_MOTION_H
#define FMPM_VOICE_MOTION_H

#include "pitch.h"
#include "voice_control.h"

struct fmpm_waveguide_bank {
    uint16_t previous[6];
    uint8_t valid, mode;
};

struct fmpm_child_reed {
    int32_t reciprocal_target, reciprocal, committed;
    int16_t target, rate, position, embouchure;
    uint8_t time;
    bool active, previous_active, time_valid, inputs_valid;
};

struct fmpm_motion_tables { uint8_t growl_speed[128][2]; };
struct fmpm_motion_bank {
    int32_t throat_period;
    int16_t previous[4];
    uint8_t valid, pressure;
};

int fmpm_waveguide_writes(struct fmpm_waveguide_bank *bank, const struct fmpm_preset *preset,
                           const struct fmpm_voice_sources *tables, uint8_t key, uint8_t event_key,
                           struct fmpm_pitch_base base, unsigned lane, struct fmpm_coefficient_write output[4]);
int fmpm_child_writes(struct fmpm_child_reed *state, const struct fmpm_preset *preset,
                       const struct fmpm_voice_sources *tables, uint8_t key, int16_t fine,
                       int16_t position, int16_t embouchure, uint8_t glide,
                       struct fmpm_coefficient_write output[2]);
int32_t fmpm_throat_period(const struct fmpm_preset *preset, const struct fmpm_voice_sources *tables,
                           uint8_t key, struct fmpm_pitch_base base);
int fmpm_motion_writes(struct fmpm_motion_bank *bank, const struct fmpm_preset *preset,
                        const struct fmpm_voice_sources *tables, const struct fmpm_motion_tables *motion,
                        const uint8_t sources[128], uint8_t key, uint8_t pressure, bool gate, bool note_on,
                        struct fmpm_coefficient_write output[7]);

#endif

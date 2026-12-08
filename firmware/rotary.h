#ifndef FMPM_ROTARY_H
#define FMPM_ROTARY_H

#include <stdint.h>

enum { FMPM_ROTARY_HISTORY = 256 };

struct fmpm_rotary_config {
    uint32_t increment;
    float excursion;
    float shelves[2][3];
    float mid[5];
};

struct fmpm_rotary {
    float *history;
    uint32_t phase;
    unsigned cursor, lane, offset[4];
    float smoothed[4], fraction[4], gain[3];
    float shelves[3], mid[2];
};

void fmpm_rotary_reset(struct fmpm_rotary *state, float *history);
void fmpm_rotary_process(struct fmpm_rotary *state, const struct fmpm_rotary_config *config,
                         unsigned frames, const float *mono, float *stereo);

#endif

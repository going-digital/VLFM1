#ifndef FMPM_TREMOLO_H
#define FMPM_TREMOLO_H

#include <stdint.h>

enum { FMPM_TREMOLO_HISTORY = 65 };

struct fmpm_tremolo_config {
    uint32_t increment;
    float bias, keep, step, midpoint, depth, output;
    float highpass[3], lowpass[3];
};

struct fmpm_tremolo {
    float *history;
    uint32_t phase;
    unsigned head, lane;
    float previous, high, low, smoothed, gain;
};

void fmpm_tremolo_rate(struct fmpm_tremolo_config *config, unsigned rate);
void fmpm_tremolo_reset(struct fmpm_tremolo *state, float *history);
void fmpm_tremolo_process(struct fmpm_tremolo *state, const struct fmpm_tremolo_config *config,
                         unsigned frames, const float *mono, float *stereo);

#endif

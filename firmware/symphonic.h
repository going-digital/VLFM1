#ifndef FMPM_SYMPHONIC_H
#define FMPM_SYMPHONIC_H

#include <stdint.h>

struct fmpm_symphonic_tap {
    uint32_t offset, slow_phase, fast_phase;
    float bias, rate, feedback, center, slow_depth, fast_depth;
};

struct fmpm_symphonic_config {
    struct fmpm_symphonic_tap taps[3];
    uint32_t writes[2], increment[2];
    float filter[2][2][3];
    float cross_input, right_input, dry[2], wet[2][2];
};

struct fmpm_symphonic {
    const struct fmpm_symphonic_config *config;
    float *history;
    unsigned mask, cursor, lane, live_first, live_last;
    uint32_t phase[2], tap_offset[3];
    float smoothed[3], fraction[3], filter[2][3];
};

/* Keep config resident. The caller supplies a power-of-two history. */
int fmpm_symphonic_reset(struct fmpm_symphonic *state, const struct fmpm_symphonic_config *config,
                        float *history, unsigned samples);
/* Returns -1 before the first frame whose history would alias differently from the reference ring. */
int fmpm_symphonic_process(struct fmpm_symphonic *state, unsigned frames, float *stereo);

#endif

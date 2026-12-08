#ifndef FMPM_CHORUS_H
#define FMPM_CHORUS_H

#include <stdint.h>

struct fmpm_chorus_config {
    uint16_t read_offset[2], write_offset[2], depth[2];
    uint32_t phase_increment, right_phase;
    float input_filter[2][2][3];
    float feedback[2], wet[2], input_right;
};

struct fmpm_chorus {
    struct fmpm_chorus_config config;
    float *ram[2];
    unsigned length[2], head[2], base_age[2], age[2];
    unsigned elapsed, max_age, lane;
    uint32_t phase;
    float fraction[2], filter_history[2][3];
};

/* A shared history is used when the original left and right stores coincide.
 * Otherwise, both lines must fit without crossing the other line's writes. */
int fmpm_chorus_reset(struct fmpm_chorus *state, const struct fmpm_chorus_config *config,
                          float *ram, unsigned capacity);
void fmpm_chorus_process(struct fmpm_chorus *state, unsigned frames, float *stereo);

#endif

#ifndef FMPM_ROOM3_H
#define FMPM_ROOM3_H

#include <stdbool.h>
#include <stdint.h>

enum { FMPM_ROOM3_LINES = 9 };

struct fmpm_room3_config {
    uint16_t lengths[FMPM_ROOM3_LINES], ages[FMPM_ROOM3_LINES];
    uint16_t early_age, late_ages[2][4];
    float input_filter[2][3], input_feedback;
    float diffusion[4][4], feedback[4][3], early_gain, late_gain;
};

struct fmpm_room3 {
    float *history;
    uint16_t start[FMPM_ROOM3_LINES], head[FMPM_ROOM3_LINES];
    unsigned elapsed, max_age;
    float input[3], delayed[4];
};

bool fmpm_room3_reset(struct fmpm_room3 *state, const struct fmpm_room3_config *config,
                      float *history, unsigned capacity);
void fmpm_room3_process(struct fmpm_room3 *state, const struct fmpm_room3_config *config,
                        unsigned frames, float *stereo);

#endif

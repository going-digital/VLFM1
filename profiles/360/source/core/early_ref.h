#ifndef FMPM_EARLY_REF_H
#define FMPM_EARLY_REF_H

#include <stdint.h>

enum { FMPM_EARLY_PICKUPS = 7, FMPM_EARLY_LINES = 7 };

struct fmpm_early_ref_config {
    uint16_t lengths[FMPM_EARLY_LINES];
    uint16_t ages[2][FMPM_EARLY_PICKUPS];
    float input_filter[2][3];
    float diffusion[4][4];
    float pickups[2][FMPM_EARLY_PICKUPS];
    float pickup_feedback[4]; // Previous tap, current tap, pole, and return gain.
};

struct fmpm_early_ref_line {
    float *samples;
    unsigned head, length;
};

struct fmpm_early_ref {
    const struct fmpm_early_ref_config *config;
    struct fmpm_early_ref_line lines[FMPM_EARLY_LINES];
    unsigned elapsed, max_age, first_pickup;
    float input[3], dry[2], wet[2];
    float feedback_input, feedback_state;
};

/* The caller supplies full-precision history and retains the configuration. */
int fmpm_early_ref_reset(struct fmpm_early_ref *state, const struct fmpm_early_ref_config *config,
                         const float dry[2], const float wet[2], float *history, unsigned capacity);
void fmpm_early_ref_process(struct fmpm_early_ref *state, unsigned frames, float *stereo);

#endif

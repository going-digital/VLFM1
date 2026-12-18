#ifndef FMPM_AURAL_EXCITER_H
#define FMPM_AURAL_EXCITER_H

#include "meg_dynamics.h"

struct fmpm_exciter_config {
    float input_gain, input_feedback[2];
    float output_feedback;
    float drive, mix;
};

struct fmpm_exciter {
    struct fmpm_meg_detector detector;
    float input[2], filtered[2];
    float shaped, wet, dry;
};

void fmpm_exciter_controls(struct fmpm_exciter_config *config, unsigned drive, unsigned mix);
void fmpm_exciter_process(struct fmpm_exciter *state, const struct fmpm_exciter_config *config,
                          unsigned frames, const float *mono, float *stereo);

#endif

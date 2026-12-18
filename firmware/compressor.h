#ifndef FMPM_COMPRESSOR_H
#define FMPM_COMPRESSOR_H

#include "meg_dynamics.h"

struct fmpm_compressor_config {
    struct fmpm_meg_dynamics dynamics;
    float output;
};

struct fmpm_compressor {
    struct fmpm_meg_detector detector;
    float input, filtered, delayed;
};

/* Adjust coefficients from the saved Yamaha control values. */
void fmpm_compressor_controls(struct fmpm_compressor_config *config,
                              unsigned attack, unsigned threshold, unsigned output);

void fmpm_compressor_release_ratio(struct fmpm_compressor_config *config, unsigned release, unsigned ratio);

void fmpm_compressor_process(struct fmpm_compressor *state, const struct fmpm_compressor_config *config,
                             unsigned frames, const float *mono, float *stereo);

#endif

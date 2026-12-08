#ifndef FMPM_PHASER_H
#define FMPM_PHASER_H

#include <stdint.h>

/* Coefficients of the Yamaha software Phaser, in signal-flow order. */
struct fmpm_phaser_config {
    float filter[2][2][3];       /* Previous input, current input, previous output. */
    float dry[2], input_left, input_cross, input_right;
    float stage_pickup[2][3];   /* Previous outputs from all-pass sections 3–5. */
    float feedback[2][2];        /* Left and right pickups fed to each channel. */
    float wet_left[3], wet_right;
    float lfo_bias[2], lfo_depth[2];
    uint32_t increment, right_phase;
};

struct fmpm_phaser {
    float filter_state[2][3], history[2][6];
    uint32_t phase;
};

/* Zero-initialize state and provide the Yamaha software coefficients.
 * Samples and state are binary32. Intermediate arithmetic follows the
 * archived scalar kernel's binary64 precision and store boundaries.
 * FMPM_PHASER_FLOAT selects binary32 intermediates for a target without binary64. */
void fmpm_phaser_process(struct fmpm_phaser *state, const struct fmpm_phaser_config *config,
                         unsigned frames, float *stereo);

#endif

#include "compressor.h"

#pragma STDC FP_CONTRACT OFF

#define Q15(word) ((word) * (1.0f / 32768.0f))

void fmpm_compressor_process(struct fmpm_compressor *state, const struct fmpm_compressor_config *config,
                             unsigned frames, const float *mono, float *stereo)
{
    for (unsigned i = 0; i < frames; ++i) {
        float input = fmpm_meg_q24(fmpm_meg_saturate(mono[i] * 0.25f));
        float filtered = fmpm_meg_q24(fmpm_meg_saturate(Q15(0x3fe9 * 2) * (input - state->input) +
                                                        Q15(0x3fd1 * 2) * state->filtered));
        state->input = input;
        state->filtered = filtered;

        /* The audio path shares the detector's DC blocker. */
        float gain = fmpm_meg_gain(&state->detector, &config->dynamics, filtered);
        float output = fmpm_meg_q24(fmpm_meg_saturate(state->delayed * config->output));
        state->delayed = fmpm_meg_q24(fmpm_meg_saturate(4.0f * gain * filtered));
        stereo[2 * i] = stereo[2 * i + 1] = 2.0f * output;
    }
}

#undef Q15

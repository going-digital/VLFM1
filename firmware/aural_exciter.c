#include "aural_exciter.h"

#pragma STDC FP_CONTRACT OFF

#define Q15(word) ((word) * (1.0f / 32768.0f))

/* The MEG uses the 2:1 control curve for the quadratic component of the
 * enhancer. The release and sensing gain differ from the Compressor. */
static const struct fmpm_meg_dynamics exciter_dynamics = {
    Q15(0x05a8 * 32), Q15(0x7fff), Q15(0x016f), Q15(0x7fde), FMPM_MEG_RATIO_2,
};

void fmpm_exciter_controls(struct fmpm_exciter_config *config, unsigned drive, unsigned mix)
{
    config->drive = drive * (258.0f * 0x1p-14f);
    /* The two MEG near-unity transfers precede the scaled harmonic return. */
    config->mix = mix * (129.0f * 0x1p-15f * (32767.0f * 0x1p-15f) * (32767.0f * 0x1p-15f));
}

void fmpm_exciter_process(struct fmpm_exciter *state, const struct fmpm_exciter_config *config,
                          unsigned frames, const float *mono, float *stereo)
{
    const float output_gain = 0.5f * (1.0f + config->output_feedback);
    for (unsigned i = 0; i < frames; ++i) {
        float input = fmpm_meg_saturate(mono[i] * 0.25f);
        float boosted = fmpm_meg_q24(fmpm_meg_saturate(Q15(0x7fff * 2) * input));
        float filtered = fmpm_meg_q24(fmpm_meg_saturate(
            config->input_gain * (boosted - 2.0f * state->input[0] + state->input[1]) +
            config->input_feedback[0] * state->filtered[0] +
            config->input_feedback[1] * state->filtered[1]));
        state->input[1] = state->input[0];
        state->input[0] = boosted;
        state->filtered[1] = state->filtered[0];
        state->filtered[0] = filtered;

        float driven = fmpm_meg_q24(fmpm_meg_saturate(config->drive * filtered));
        float gain = fmpm_meg_gain(&state->detector, &exciter_dynamics, driven);
        /* Quantize the signed multiplier down to Q15 before squaring. */
        float multiplier = (int)((1.0f + gain * driven) * 32768.0f) * 0x1p-15f - 1.0f;
        float harmonic = fmpm_meg_q24(multiplier * driven);
        float shaped = fmpm_meg_q24(fmpm_meg_saturate(8.0f * driven + 10.0f * harmonic));

        /* The two branches reach the Variation return with the same delay. */
        float output = fmpm_meg_saturate(4.0f * (state->dry + config->mix * state->wet));
        state->dry = 0.5f * input;
        state->wet = fmpm_meg_q24(fmpm_meg_saturate(
            output_gain * (shaped - state->shaped) + config->output_feedback * state->wet));
        state->shaped = shaped;
        stereo[2 * i] = stereo[2 * i + 1] = 2.0f * output;
    }
}

#undef Q15

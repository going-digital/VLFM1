#include "meg_dynamics.h"
#include <stdint.h>

#pragma STDC FP_CONTRACT OFF

/* The Variation program uses linear segments between detector breakpoints.
 * These slope/intercept pairs fold the MEG shifts at 0x175 through 0x17c. */
static const float gain_lines[][8][2] = {
    [FMPM_MEG_RATIO_2] = {
        {0x1.4d40000000000p+5f, -0x1.4d40000000000p-4f},
        {0x1.a6a3000000000p+5f, -0x1.0003000000000p-3f},
        {0x1.a276000000000p+4f, 0x1.559a000000000p-4f},
        {0x1.28fc000000000p+3f, 0x1.635e800000000p-2f},
        {0x1.a5a0000000000p+1f, 0x1.1179400000000p-1f},
        {0x1.2b78000000000p+0f, 0x1.5572400000000p-1f},
        {0x1.e760000000000p-3f, 0x1.9115400000000p-1f},
        {0x1.b900000000000p-5f, 0x1.c039400000000p-1f},
    },
    [FMPM_MEG_RATIO_5] = {
        {0x1.03e8000000000p+6f, -0x1.03e8000000000p-3f},
        {0x1.2a54800000000p+6f, -0x1.50c1000000000p-3f},
        {0x1.ee72000000000p+4f, 0x1.6a1f000000000p-3f},
        {0x1.1d3c000000000p+3f, 0x1.0a71c00000000p-1f},
        {0x1.4930000000000p+1f, 0x1.6fe9c00000000p-1f},
        {0x1.7c50000000000p-1f, 0x1.aa70c00000000p-1f},
        {0x1.d2e0000000000p-4f, 0x1.d2af400000000p-1f},
        {0x1.3c80000000000p-6f, 0x1.eaeb400000000p-1f},
    },
    [FMPM_MEG_RATIO_10] = {
        {0x1.21f0000000000p+6f, -0x1.21f0000000000p-3f},
        {0x1.420b800000000p+6f, -0x1.6227000000000p-3f},
        {0x1.f726000000000p+4f, 0x1.aee1000000000p-3f},
        {0x1.0ed4000000000p+3f, 0x1.2396400000000p-1f},
        {0x1.2380000000000p+1f, 0x1.8690400000000p-1f},
        {0x1.3980000000000p-1f, 0x1.bbd8400000000p-1f},
        {0x1.5740000000000p-4f, 0x1.ddab400000000p-1f},
        {0x1.6b00000000000p-7f, 0x1.f049400000000p-1f},
    },
};

float fmpm_meg_gain(struct fmpm_meg_detector *state, const struct fmpm_meg_dynamics *config, float sample)
{
    float magnitude = sample < 0.0f ? -sample : sample;
    magnitude = fmpm_meg_q24(fmpm_meg_saturate(config->sensitivity * magnitude));

    /* The slower peak follower receives the decay of the first one. */
    float peak = config->release * state->peak;
    state->peak = fmpm_meg_q24(peak > magnitude ? peak : magnitude);
    float held = config->release * state->held_peak + (1.0f - config->release) * state->peak;
    state->held_peak = fmpm_meg_q24(held > magnitude ? held : magnitude);

    /* A cleared state starts with the settled gain for silence. */
    float reduction = config->attack * (state->target + state->previous_target) +
                      (1.0f - 2.0f * config->attack) * state->reduction;
    state->reduction = reduction;
    state->previous_target = state->target;
    state->target = 0.0f;
    float level = state->held_peak * config->threshold;
    if (level >= 0x1p-9f) {
        union { float value; uint32_t bits; } detector = {.value = level};
        /* The knees double up to 1/8, followed by a final knee at 1/2. */
        unsigned segment = (detector.bits >> 23) - (127 - 9);
        segment -= segment >= 7;
        const float *line = gain_lines[config->ratio][segment];
        state->target = line[0] * level + line[1];
    }

    const float unity = 32767.0f / 32768.0f;
    return (int)((unity - reduction) * 32768.0f) * 0x1p-15f;
}

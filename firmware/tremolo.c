/* AnaWurl's zero-phase, zero-delay-modulation profile from the archived
 * Yamaha Tremolo kernel at 10023110. Both outputs read the same history. */
#include "tremolo.h"
#include "memory.h"

#pragma STDC FP_CONTRACT OFF

#if defined(FMPM_FM1) || defined(FMPM_TREMOLO_FLOAT)
typedef float live_sample;
#else
typedef double live_sample;
#endif

enum { PHASE_MASK = 0x7fffff, PHASE_HALF = 0x400000 };

void fmpm_tremolo_rate(struct fmpm_tremolo_config *config, unsigned rate)
{
    /* Native clock codes for the upper, nonuniform portion of the control. */
    static const uint8_t upper_clocks[] = {
        33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 46, 48, 50, 52,
        54, 56, 58, 60, 62, 64, 66, 68, 72, 76, 80, 84, 88, 92, 96, 100,
        104, 108, 112, 116, 120, 128, 129, 130, 131, 132, 133, 134, 135, 136, 137, 138,
        139, 141, 143, 145, 147, 149, 151, 153, 155, 157, 159, 161, 163, 167, 171,
    };
    unsigned clock = rate < 65 ? (rate + 1u) >> 1 : upper_clocks[rate - 65u];
    config->increment = clock << 6;
    config->step = config->increment * 0x1p-22f;
    config->keep = 1.0f - config->step;
}

void fmpm_tremolo_reset(struct fmpm_tremolo *state, float *history)
{
    *state = (struct fmpm_tremolo){.history = history};
    memset(history, 0, FMPM_TREMOLO_HISTORY * sizeof(*history));
}

static void update_gain(struct fmpm_tremolo *state, const struct fmpm_tremolo_config *config)
{
    state->phase = (state->phase + config->increment) & PHASE_MASK;
    unsigned triangle = state->phase ^ ((state->phase & PHASE_HALF) ? PHASE_MASK : 0u);
    float target = (float)triangle * 0x1p-22f - config->bias;
    state->smoothed = (float)((live_sample)state->smoothed * config->keep + (live_sample)target * config->step);
    float position = (state->smoothed - config->midpoint) * 4.0f;
    if (position > 1.0f)
        position = 1.0f;
    if (position < -1.0f)
        position = -1.0f;
    state->gain = (float)(1.0 + (live_sample)position * config->depth);
}

void fmpm_tremolo_process(struct fmpm_tremolo *state, const struct fmpm_tremolo_config *config,
                         unsigned frames, const float *mono, float *stereo)
{
    const float *highpass = config->highpass;
    const float *lowpass = config->lowpass;
    for (unsigned frame = 0; frame < frames; ++frame) {
        if (state->lane == 0)
            update_gain(state, config);

        float sample = mono[frame];
        live_sample high = ((live_sample)state->high * highpass[2] + (live_sample)sample * highpass[1]) +
                           (live_sample)state->previous * highpass[0];
        float low = (float)(((live_sample)state->low * lowpass[2] + (live_sample)state->high * lowpass[0]) +
                            high * lowpass[1]);
        state->previous = sample;
        state->high = (float)high;
        state->low = low;

        float delayed = state->history[state->head];
        state->history[state->head] = low * 2.0f;
        if (++state->head == FMPM_TREMOLO_HISTORY)
            state->head = 0;
        state->lane = (state->lane + 1u) & 3u;
        stereo[2 * frame] = stereo[2 * frame + 1] = (float)(((live_sample)delayed * state->gain) * config->output);
    }
}

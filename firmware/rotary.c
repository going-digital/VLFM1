/* Rotary Speaker from the archived Yamaha software kernel at 10022CD0.
 * The FM-1 feeds the same mono insert signal to both inputs. */
#include "rotary.h"
#include "memory.h"
#include <stdbool.h>

#pragma STDC FP_CONTRACT OFF

enum { PHASE_MASK = 0x7fffff, HISTORY_MASK = FMPM_ROTARY_HISTORY - 1 };

void fmpm_rotary_reset(struct fmpm_rotary *state, float *history)
{
    *state = (struct fmpm_rotary){.history = history};
    memset(history, 0, FMPM_ROTARY_HISTORY * sizeof(*history));
}

static void update_taps(struct fmpm_rotary *state, uint32_t increment, float excursion)
{
    const uint32_t phase_offset[] = {0, 0x556000, 0x2aa000, 0x600000};
    state->phase = (state->phase + increment) & PHASE_MASK;
    float rate = (float)increment * 0x1p-23f;
    for (unsigned tap = 0; tap < 4; ++tap) {
        bool fast = tap == 3;
        uint32_t phase = ((fast ? state->phase * 2u : state->phase) - phase_offset[tap]) & PHASE_MASK;
        float triangle = (float)(phase ^ ((phase & 0x400000u) ? PHASE_MASK : 0)) * 0x1p-22f;
        float step = fast ? rate * 2.0f : rate;
        float smooth = (triangle - 0.5f) * step + (1.0f - 2.0f * step) * state->smoothed[tap];
        state->smoothed[tap] = smooth;
        float position = (smooth + 0.125f) * 4.0f;
        float delay = position * excursion;
        int whole = (int)delay;
        /* The generator bounds both interpolated reads for every profile. */
        state->offset[tap] = (unsigned)(whole + 2);
        state->fraction[tap] = delay - (float)whole;
        if (!fast)
            state->gain[tap] = 1.0f - 0.998046875f * position;
    }
}

void fmpm_rotary_process(struct fmpm_rotary *state, const struct fmpm_rotary_config *config,
                         unsigned frames, const float *mono, float *stereo)
{
    const float *low = config->shelves[0], *high = config->shelves[1], *mid = config->mid;
    for (unsigned frame = 0; frame < frames; ++frame) {
        if (state->lane == 0)
            update_taps(state, config->increment, config->excursion);
        float sample = mono[frame];
        float band = mid[0] * sample + state->mid[0];
        state->mid[0] = mid[1] * sample + mid[3] * band + state->mid[1];
        state->mid[1] = mid[2] * sample + mid[4] * band;
        float shelf = (low[2] * state->shelves[1] + low[1] * band) + low[0] * state->shelves[0];
        float filtered = (high[2] * state->shelves[2] + high[0] * state->shelves[1]) + high[1] * shelf;
        state->shelves[0] = band;
        state->shelves[1] = shelf;
        state->shelves[2] = filtered;

        float taps[4];
        unsigned cursor = state->cursor;
        for (unsigned tap = 0; tap < 4; ++tap) {
            unsigned index = (cursor + state->offset[tap]) & HISTORY_MASK;
            float near = state->history[index], far = state->history[(index + 1) & HISTORY_MASK];
            taps[tap] = near + (far - near) * state->fraction[tap];
        }
        state->history[(cursor + 1) & HISTORY_MASK] = 2.0f * filtered;
        state->history[cursor] = 0.0f;
        const float tap_gain = 0.611328125f;
        float shared = taps[3] * tap_gain + taps[2] * state->gain[2] * tap_gain;
        stereo[2 * frame] = shared + taps[0] * state->gain[0] * tap_gain;
        stereo[2 * frame + 1] = shared + taps[1] * state->gain[1] * tap_gain;
        state->cursor = (cursor - 1) & HISTORY_MASK;
        state->lane = (state->lane + 1) & 3u;
    }
}

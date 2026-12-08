/* Recovered Yamaha software Symphonic kernel at 10022910. */
#include "symphonic.h"
#include "memory.h"

#pragma STDC FP_CONTRACT OFF

enum { REFERENCE_MASK = 131071, PHASE_MASK = 0x7fffff };

#if defined(FMPM_FM1) || defined(FMPM_SYMPHONIC_FLOAT)
typedef float live_sample;
#else
typedef double live_sample;
#endif

int fmpm_symphonic_reset(struct fmpm_symphonic *state, const struct fmpm_symphonic_config *config,
                        float *history, unsigned samples)
{
    if (!config || !history || !samples || samples > REFERENCE_MASK + 1u || (samples & (samples - 1)))
        return -1;
    *state = (struct fmpm_symphonic){.config = config, .history = history, .mask = samples - 1};
    unsigned left = config->writes[0] & REFERENCE_MASK;
    unsigned right = config->writes[1] & REFERENCE_MASK;
    unsigned earlier = left < right ? left : right;
    unsigned later = left < right ? right : left;
    state->live_first = later + 1;
    state->live_last = earlier + state->mask;
    if (state->live_last > REFERENCE_MASK)
        state->live_last = REFERENCE_MASK;
    memset(history, 0, samples * sizeof(*history));
    return 0;
}

static live_sample triangle(uint32_t phase)
{
    phase &= PHASE_MASK;
    return (live_sample)(phase ^ ((phase & 0x400000) ? PHASE_MASK : 0));
}

#if !defined(FMPM_SYMPHONIC_COMPACT_ONLY)
/* A read precedes both writes in its frame. The right write wins a tie. */
static unsigned last_write(uint32_t offset, const uint32_t writes[2], unsigned mask)
{
    unsigned left = ((offset - writes[0] - 1u) & mask) + 1;
    unsigned right = ((offset - writes[1] - 1u) & mask) + 1;
    return left < right ? 2 * left : 2 * right + 1;
}
#endif

static int advance_modulation(struct fmpm_symphonic *state)
{
    const struct fmpm_symphonic_config *cfg = state->config;
    uint32_t phase[2], offsets[3];
    float smoothed[3], fractions[3];
    for (unsigned i = 0; i < 2; ++i)
        phase[i] = (state->phase[i] + cfg->increment[i]) & PHASE_MASK;
    for (unsigned i = 0; i < 3; ++i) {
        const struct fmpm_symphonic_tap *tap = &cfg->taps[i];
        live_sample slow = triangle(phase[0] - tap->slow_phase);
        live_sample fast = triangle(phase[1] - tap->fast_phase);
        live_sample smooth = (slow * 0x1p-22f - tap->bias) * tap->rate +
                             (live_sample)tap->feedback * state->smoothed[i];
        smoothed[i] = (float)smooth;
        live_sample held = i == 2 ? smooth : (live_sample)smoothed[i];
        live_sample delay = ((held - tap->center) * tap->slow_depth) * 4 +
                             (fast * tap->fast_depth) * 0x1p-22f;
        if (i != 0)
            delay = (float)delay;
        if (!(delay >= -0x1p31f && delay < 0x1p31f))
            return -1;
        int32_t integer = (int32_t)delay;
        uint32_t offset = (tap->offset + (uint32_t)integer) & REFERENCE_MASK;
        /* In this interval both writers are within the smaller ring's history. */
        if (state->mask != REFERENCE_MASK && (offset < state->live_first || offset >= state->live_last)) {
#if defined(FMPM_SYMPHONIC_COMPACT_ONLY)
            /* The FM-1 generator checks this interval for every loaded row. */
            return -1;
#else
            for (unsigned point = 0; point < 2; ++point)
                if (last_write(offset + point, cfg->writes, state->mask) !=
                    last_write(offset + point, cfg->writes, REFERENCE_MASK))
                    return -1;
#endif
        }
        offsets[i] = offset;
        fractions[i] = (float)(delay - (live_sample)integer);
    }
    state->phase[0] = phase[0];
    state->phase[1] = phase[1];
    for (unsigned i = 0; i < 3; ++i) {
        state->smoothed[i] = smoothed[i];
        state->tap_offset[i] = offsets[i];
        state->fraction[i] = fractions[i];
    }
    return 0;
}

static float prefilter(struct fmpm_symphonic *state, unsigned channel, float input)
{
    const float (*c)[3] = state->config->filter[channel];
    float *s = state->filter[channel];
    live_sample x = (live_sample)c[0][1] * input;
    live_sample a = (live_sample)c[0][2] * s[1];
    live_sample b = (live_sample)c[0][0] * s[0];
    live_sample y = channel == 0 ? (a + x) + b : (a + b) + x;
    float z = (float)(((live_sample)c[1][2] * s[2] + (live_sample)c[1][0] * s[1]) +
                       (live_sample)c[1][1] * y);
    s[0] = input;
    s[1] = (float)y;
    s[2] = z;
    return z;
}

int fmpm_symphonic_process(struct fmpm_symphonic *state, unsigned frames, float *stereo)
{
    const struct fmpm_symphonic_config *cfg = state->config;
    for (unsigned frame = 0; frame < frames; ++frame, stereo += 2) {
        if (!state->lane && advance_modulation(state) != 0)
            return -1;
        float left = prefilter(state, 0, stereo[0]);
        float right = prefilter(state, 1, stereo[1]);
        live_sample taps[3];
        unsigned cursor = state->cursor;
        for (unsigned i = 0; i < 3; ++i) {
            unsigned read = (cursor + state->tap_offset[i]) & state->mask;
            live_sample near = state->history[read];
            live_sample far = state->history[(read + 1) & state->mask];
            taps[i] = (far - near) * state->fraction[i] + near;
        }
        state->history[(cursor + cfg->writes[0]) & state->mask] =
            (float)((live_sample)cfg->cross_input * right + left);
        state->history[(cursor + cfg->writes[1]) & state->mask] =
            (float)((live_sample)cfg->right_input * right);
        stereo[0] = (float)((taps[0] * cfg->wet[0][0] + taps[2] * cfg->wet[0][1]) +
                             (live_sample)cfg->dry[0] * left);
        stereo[1] = (float)((taps[1] * cfg->wet[1][0] + taps[2] * cfg->wet[1][1]) +
                             (live_sample)cfg->dry[1] * right);
        state->cursor = (cursor - 1) & state->mask;
        state->lane = (state->lane + 1) & 3u;
    }
    return 0;
}

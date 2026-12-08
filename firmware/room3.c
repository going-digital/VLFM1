/* The archived Yamaha Variation reverb for WackSax's Room 3 profile. */
#include "room3.h"

#pragma STDC FP_CONTRACT OFF

#if defined(FMPM_FM1) || defined(FMPM_ROOM3_FLOAT)
typedef float live_sample;
#else
typedef double live_sample;
#endif

enum { INPUT, INPUT_AP1, INPUT_AP2, FEEDBACK, OUTPUT_L = FEEDBACK + 4, OUTPUT_R };

bool fmpm_room3_reset(struct fmpm_room3 *state, const struct fmpm_room3_config *config,
                      float *history, unsigned capacity)
{
    struct fmpm_room3 next = {.history = history};
    unsigned used = 0;
    for (unsigned line = 0; line < FMPM_ROOM3_LINES; ++line) {
        unsigned length = config->lengths[line];
        if (!length || length > capacity - used || used > UINT16_MAX)
            return false;
        next.start[line] = (uint16_t)used;
        used += length;
        if (next.max_age < length)
            next.max_age = length;
    }
    *state = next;
    return true;
}

static inline float read_tap(const struct fmpm_room3 *state, const struct fmpm_room3_config *config,
                             unsigned line, unsigned age)
{
    if (state->elapsed < age)
        return 0.0f;
    unsigned head = state->head[line];
    unsigned offset = head - age + (head < age ? config->lengths[line] : 0);
    return state->history[state->start[line] + offset];
}

static inline void write_line(struct fmpm_room3 *state, unsigned line, float value)
{
    state->history[state->start[line] + state->head[line]] = value;
}

static inline live_sample allpass(struct fmpm_room3 *state, const struct fmpm_room3_config *config,
                                  unsigned line, unsigned stage, live_sample input)
{
    live_sample delayed = read_tap(state, config, line, config->ages[line]);
    const float *c = config->diffusion[stage];
    write_line(state, line, (float)(delayed * c[0] + input * c[1]));
    return delayed * c[2] + input * c[3];
}

void fmpm_room3_process(struct fmpm_room3 *state, const struct fmpm_room3_config *config,
                        unsigned frames, float *stereo)
{
    static const uint8_t order[2][4] = {{2, 1, 0, 3}, {3, 2, 1, 0}};
    const float *highpass = config->input_filter[0], *lowpass = config->input_filter[1];
    for (unsigned frame = 0; frame < frames; ++frame, stereo += 2) {
        float input = (float)((live_sample)0.5f * stereo[0] + (live_sample)0.5f * stereo[1]);
        live_sample high = ((live_sample)input * highpass[1] + (live_sample)state->input[0] * highpass[0]) +
                           (live_sample)state->input[1] * highpass[2];
        float low = (float)((high * lowpass[1] + (live_sample)state->input[2] * lowpass[2]) +
                            (live_sample)state->input[1] * lowpass[0]);
        state->input[0] = input;
        state->input[1] = (float)high;
        state->input[2] = low;
        live_sample predelay = read_tap(state, config, INPUT, config->ages[INPUT]);
        write_line(state, INPUT, (float)(predelay * config->input_feedback + low));
        live_sample diffuse = allpass(state, config, INPUT_AP1, 0, predelay);
        diffuse = allpass(state, config, INPUT_AP2, 1, diffuse);

        for (unsigned line = 0; line < 4; ++line) {
            unsigned index = FEEDBACK + line;
            float delayed = read_tap(state, config, index, config->ages[index]);
            const float *c = config->feedback[line];
            live_sample next = ((live_sample)delayed * c[0] + diffuse * c[1]) +
                               (live_sample)state->delayed[line] * c[2];
            write_line(state, index, (float)next);
            state->delayed[line] = delayed;
        }

        live_sample early = (live_sample)read_tap(state, config, INPUT, config->early_age) * config->early_gain;
        for (unsigned side = 0; side < 2; ++side) {
            live_sample late = 0.0f;
            for (unsigned tap = 0; tap < 4; ++tap)
                late += read_tap(state, config, FEEDBACK + order[side][tap], config->late_ages[side][tap]);
            stereo[side] = (float)allpass(state, config, OUTPUT_L + side, 2 + side, late * config->late_gain + early);
        }
        /* Keep heads at this frame's write position until all pickups read. */
        for (unsigned line = 0; line < FMPM_ROOM3_LINES; ++line)
            if (++state->head[line] == config->lengths[line])
                state->head[line] = 0;
        if (state->elapsed < state->max_age)
            ++state->elapsed;
    }
}

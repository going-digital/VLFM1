/* Compact playback of the recovered Yamaha software reflection schedule. */
#include "early_ref.h"
#include "plat.h"
#include "effect_filter.h"
#include <limits.h>
#include <stdbool.h>

#pragma STDC FP_CONTRACT OFF

#if defined(FMPM_FM1) || defined(FMPM_EARLY_FLOAT)
typedef float live_sample;
#else
typedef double live_sample;
#endif

enum { INPUT_AP, PICKUP, CROSS_L, CROSS_R, OUTPUT_L, OUTPUT_R, PRE_AP };

int fmpm_early_ref_reset(struct fmpm_early_ref *state, const struct fmpm_early_ref_config *config,
                         const float dry[2], const float wet[2], float *history, unsigned capacity)
{
    struct fmpm_early_ref next = {
        .config = config, .dry = {dry[0], dry[1]}, .wet = {wet[0], wet[1]},
        .first_pickup = UINT_MAX,
    };
    for (unsigned channel = 0; channel < 2; ++channel)
        for (unsigned tap = 0; tap < FMPM_EARLY_PICKUPS; ++tap)
            if (next.first_pickup > config->ages[channel][tap])
                next.first_pickup = config->ages[channel][tap];
    for (unsigned i = 0; i < FMPM_EARLY_LINES; ++i) {
        unsigned length = config->lengths[i];
        if (!length && i == PRE_AP)
            continue;
        if (!length || length > capacity)
            return -1;
        next.lines[i] = (struct fmpm_early_ref_line){history, 0, length};
        if (next.max_age < length)
            next.max_age = length;
        history += length;
        capacity -= length;
    }
    *state = next;
    return 0;
}

static inline float read_tap(const struct fmpm_early_ref_line *line, unsigned age, unsigned elapsed)
{
    if (elapsed < age)
        return 0.0f;
    unsigned head = line->head;
    return line->samples[head - age + (head < age ? line->length : 0)];
}

static inline void write_line(struct fmpm_early_ref_line *line, float value)
{
    line->samples[line->head] = value;
    if (++line->head == line->length)
        line->head = 0;
}

static inline live_sample allpass(struct fmpm_early_ref_line *line, unsigned elapsed,
                                  const float coefficients[4], live_sample input)
{
    live_sample delayed = elapsed < line->length ? 0.0f : line->samples[line->head];
    write_line(line, (float)fmpm_effect_add(delayed * coefficients[0], input, coefficients[1]));
    return fmpm_effect_add(delayed * coefficients[2], input, coefficients[3]);
}

enum { EARLY_PICKUP_SPAN = 64 };

/* Prepare each pickup cursor once. The scalar path covers the short spans
 * that cross a ring boundary. */
static inline bool gather_pickups(
    const struct fmpm_early_ref *state, unsigned frames, live_sample sum[2][EARLY_PICKUP_SPAN])
{
    const struct fmpm_early_ref_line *line = &state->lines[PICKUP];
    const struct fmpm_early_ref_config *cfg = state->config;
    const float *cursor[2][FMPM_EARLY_PICKUPS];
    for (unsigned channel = 0; channel < 2; ++channel)
        for (unsigned tap = 0; tap < FMPM_EARLY_PICKUPS; ++tap) {
            unsigned age = cfg->ages[channel][tap];
            unsigned head = line->head - age + (line->head < age ? line->length : 0u);
            if (line->length - head < frames)
                return false;
            cursor[channel][tap] = line->samples + head;
        }
    for (unsigned channel = 0; channel < 2; ++channel) {
        unsigned i = 0;
        /* Both frames use the same pickup coefficients and cursors. Their
         * accumulation order stays identical to independently gathered frames. */
        for (; i + 1u < frames; i += 2) {
            live_sample first = 0.0f, second = 0.0f;
#ifdef __clang__
#pragma clang loop unroll(full)
#endif
            for (unsigned tap = 0; tap < FMPM_EARLY_PICKUPS; ++tap) {
                const float *pickup = cursor[channel][tap] + i;
                const float weight = cfg->pickups[channel][tap];
                first = fmpm_effect_add(first, (live_sample)pickup[0], weight);
                second = fmpm_effect_add(second, (live_sample)pickup[1], weight);
            }
            sum[channel][i] = first;
            sum[channel][i + 1u] = second;
        }
        if (i < frames) {
            live_sample sample = 0.0f;
            for (unsigned tap = 0; tap < FMPM_EARLY_PICKUPS; ++tap)
                sample = fmpm_effect_add(sample, (live_sample)cursor[channel][tap][i],
                                         cfg->pickups[channel][tap]);
            sum[channel][i] = sample;
        }
    }
    return true;
}

PLAT_RAM_CODE void fmpm_early_ref_process(struct fmpm_early_ref *state, unsigned frames, float *stereo)
{
    const struct fmpm_early_ref_config *config = state->config;
    struct fmpm_early_ref_line *line = state->lines;
    live_sample pickups[2][EARLY_PICKUP_SPAN];
    bool gathered = frames <= EARLY_PICKUP_SPAN && frames <= state->first_pickup &&
                    state->elapsed >= state->max_age;
    if (gathered)
        gathered = gather_pickups(state, frames, pickups);
    for (unsigned i = 0; i < frames; ++i, stereo += 2) {
        unsigned elapsed = state->elapsed;
        const float (*filter)[3] = config->input_filter;
        float input = (float)((live_sample)0.5f * stereo[0] + (live_sample)0.5f * stereo[1]);
        live_sample high = fmpm_effect_add(
            fmpm_effect_add((live_sample)filter[0][2] * state->input[1], (live_sample)filter[0][1], input),
            (live_sample)filter[0][0], state->input[0]);
        live_sample low = fmpm_effect_add(
            fmpm_effect_add((live_sample)filter[1][2] * state->input[2], (live_sample)filter[1][0], state->input[1]),
            (live_sample)filter[1][1], high);
        state->input[0] = input;
        state->input[1] = (float)high;
        state->input[2] = (float)low;
        live_sample input_diffused = (float)low;
        if (line[PRE_AP].length)
            input_diffused = allpass(&line[PRE_AP], elapsed, config->diffusion[3], input_diffused);
        live_sample reflected = allpass(&line[INPUT_AP], elapsed, config->diffusion[0], input_diffused);

        /* Read before committing this frame to the pickup history. Every
         * supported pickup belongs to an earlier frame of this writer. */
        live_sample sum[2];
        for (unsigned channel = 0; channel < 2; ++channel) {
            if (gathered) {
                sum[channel] = pickups[channel][i];
                continue;
            }
            sum[channel] = 0.0f;
            for (unsigned tap = 0; tap < FMPM_EARLY_PICKUPS; ++tap)
                sum[channel] = fmpm_effect_add(sum[channel],
                    (live_sample)read_tap(&line[PICKUP], config->ages[channel][tap], elapsed),
                    config->pickups[channel][tap]);
        }
        const float *feedback = config->pickup_feedback;
        if (feedback[3] != 0.0f) {
            float tap = read_tap(&line[PICKUP], config->ages[0][FMPM_EARLY_PICKUPS - 1], elapsed);
            state->feedback_state = (float)(((live_sample)feedback[2] * state->feedback_state +
                                             (live_sample)feedback[1] * tap) +
                                            (live_sample)feedback[0] * state->feedback_input);
            state->feedback_input = tap;
            reflected += (live_sample)feedback[3] * state->feedback_state;
        }
        write_line(&line[PICKUP], (float)reflected);

        /* The oldest readable sample is at the write head. */
        float previous_l = elapsed >= line[CROSS_L].length ? line[CROSS_L].samples[line[CROSS_L].head] : 0.0f;
        float previous_r = elapsed >= line[CROSS_R].length ? line[CROSS_R].samples[line[CROSS_R].head] : 0.0f;
        float cross_l = (float)(sum[1] + previous_l);
        float cross_r = (float)(sum[0] + previous_r);
        write_line(&line[CROSS_L], (float)sum[0]);
        write_line(&line[CROSS_R], (float)sum[1]);
        float left = (float)allpass(&line[OUTPUT_L], elapsed, config->diffusion[1], cross_l);
        float right = (float)allpass(&line[OUTPUT_R], elapsed, config->diffusion[2], cross_r);
        stereo[0] = (float)((live_sample)state->wet[0] * left + (float)((live_sample)state->dry[0] * stereo[0]));
        stereo[1] = (float)((live_sample)state->wet[1] * right + (float)((live_sample)state->dry[1] * stereo[1]));
        if (elapsed < state->max_age)
            ++state->elapsed;
    }
}

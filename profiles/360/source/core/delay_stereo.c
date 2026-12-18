/* Separate feedback histories for the archived Yamaha Echo and Cross Delay. */
#include "delay_stereo.h"
#include "plat.h"
#include "effect_filter.h"

#pragma STDC FP_CONTRACT OFF

enum { RING_SAMPLES = 131072, OFFSET_MASK = RING_SAMPLES - 4 };

static unsigned prior_age(uint32_t read, uint32_t write)
{
    unsigned age = ((read & OFFSET_MASK) - (write & OFFSET_MASK)) & OFFSET_MASK;
    return age ? age : RING_SAMPLES;
}

int fmpm_delay_stereo_reset(struct fmpm_delay_stereo *delay, const struct fmpm_delay_stereo_config *config,
                            float *history, unsigned capacity)
{
    if (!delay || !config || !history)
        return -1;
    const float (*mix)[3] = config->taps;
    const float (*feedback)[2] = config->feedback;
    unsigned used[] = {
        mix[0][0] != 0 || feedback[0][0] != 0 || feedback[1][0] != 0,
        mix[1][0] != 0 || feedback[0][1] != 0 || feedback[1][1] != 0,
        mix[0][1] != 0 || mix[1][1] != 0,
        mix[0][2] != 0 || mix[1][2] != 0,
    };
    struct fmpm_delay_stereo state = {.config = config};
    for (unsigned i = 0; i < 4; ++i) {
        if (!used[i])
            continue;
        unsigned left = prior_age(config->read_offset[i], config->write_offset[0]);
        unsigned right = prior_age(config->read_offset[i], config->write_offset[1]);
        /* Both reads happen before this group is written. The left write
         * follows the right write and wins when both address the same cell. */
        unsigned line = right < left;
        unsigned age = line ? right : left;
        state.age[i] = age;
        state.writer[i] = line;
        if (state.length[line] < age)
            state.length[line] = age;
        if (state.max_age < age)
            state.max_age = age;
    }
    if (state.length[0] + state.length[1] > capacity)
        return -1;
    state.history[0] = history;
    state.history[1] = history + state.length[0];
    *delay = state;
    return 0;
}

enum { DELAY_SPAN = 32 };
static const float unwritten[DELAY_SPAN];

static void stereo_span(struct fmpm_delay_stereo *delay, unsigned frames, float *stereo,
                        const float *const read[4], float *const write[2])
{
    const struct fmpm_delay_stereo_config *cfg = delay->config;
    const float left_input = delay->right_only ? 0.0f : 1.0f;
    for (unsigned frame = 0; frame < frames; ++frame, stereo += 2) {
        float left = fmpm_effect_filter(cfg->input_filter[0], delay->filter_state[0], stereo[0]);
        float right = fmpm_effect_filter(cfg->input_filter[1], delay->filter_state[1], stereo[1]);
        float recent_left = read[0][frame], recent_right = read[1][frame];
        float tap_left = read[2][frame], tap_right = read[3][frame];

        float a = fmpm_effect_add(delay->previous[0] * cfg->damping[0][0], recent_left, cfg->damping[0][1]);
        float b = fmpm_effect_add(delay->previous[1] * cfg->damping[1][0], recent_right, cfg->damping[1][1]);
        delay->previous[0] = recent_left;
        delay->previous[1] = recent_right;
        float next_left = fmpm_effect_add(fmpm_effect_add(fmpm_effect_add(left * left_input, right, cfg->right_input[0]),
                                       a, cfg->feedback[0][0]), b, cfg->feedback[0][1]);
        float next_right = fmpm_effect_add(fmpm_effect_add(right * cfg->right_input[1],
                                         b, cfg->feedback[1][1]), a, cfg->feedback[1][0]);
        write[1][frame] = next_right;
        write[0][frame] = next_left;

        float echo_left = fmpm_effect_add(fmpm_effect_add(recent_left * cfg->taps[0][0],
                                        tap_left, cfg->taps[0][1]), tap_right, cfg->taps[0][2]);
        float echo_right = fmpm_effect_add(fmpm_effect_add(recent_right * cfg->taps[1][0],
                                         tap_right, cfg->taps[1][2]), tap_left, cfg->taps[1][1]);
        float direct_left = fmpm_effect_add(left * cfg->direct[0][0], right, cfg->direct[0][1]);
        float direct_right = fmpm_effect_add(right * cfg->direct[1][1], left, cfg->direct[1][0]);
        stereo[0] = echo_left + direct_left;
        stereo[1] = echo_right + direct_right;
    }
}

/* Reserve an uninterrupted span. Keeping the reservation between render
 * jobs avoids resolving all six ring positions on each short effect call. */
static unsigned stereo_reserve_span(struct fmpm_delay_stereo *delay)
{
    unsigned count = DELAY_SPAN;
    unsigned elapsed = delay->elapsed;
    for (unsigned n = 0; n < 4; ++n) {
        unsigned age = delay->age[n];
        if (!age || age > elapsed) {
            delay->span_read[n] = unwritten;
            if (age && age - elapsed < count)
                count = age - elapsed;
        } else {
            unsigned line = delay->writer[n];
            unsigned length = delay->length[line];
            unsigned head = delay->head[line];
            unsigned index = head - age + (head < age ? length : 0);
            delay->span_read[n] = delay->history[line] + index;
            if (length - index < count)
                count = length - index;
        }
    }
    for (unsigned line = 0; line < 2; ++line) {
        unsigned length = delay->length[line];
        unsigned head = delay->head[line];
        delay->span_write[line] = length ? delay->history[line] + head : 0;
        if (length && length - head < count)
            count = length - head;
    }
    for (unsigned line = 0; line < 2; ++line) {
        unsigned next = delay->head[line] + count;
        delay->head[line] = next < delay->length[line] ? next : 0;
    }
    elapsed += count;
    delay->elapsed = elapsed < delay->max_age ? elapsed : delay->max_age;
    return count;
}

PLAT_RAM_CODE void fmpm_delay_stereo_process(struct fmpm_delay_stereo *delay, unsigned frames, float *stereo)
{
    float discard[DELAY_SPAN];
    while (frames) {
        if (delay->span_cursor == delay->span_end) {
            delay->span_cursor = 0;
            delay->span_end = (uint8_t)stereo_reserve_span(delay);
        }
        unsigned start = delay->span_cursor;
        unsigned count = delay->span_end - start;
        if (count > frames)
            count = frames;
        const float *read[4] = {delay->span_read[0] + start, delay->span_read[1] + start,
                                delay->span_read[2] + start, delay->span_read[3] + start};
        float *write[2] = {delay->span_write[0] ? delay->span_write[0] + start : discard,
                           delay->span_write[1] ? delay->span_write[1] + start : discard};
        stereo_span(delay, count, stereo, read, write);
        delay->span_cursor += (uint8_t)count;
        stereo += 2 * count;
        frames -= count;
    }
}

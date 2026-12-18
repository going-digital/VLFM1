/* Separate feedback histories for the archived Yamaha Echo and Cross Delay. */
#include "delay_stereo.h"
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

static inline float read_tap(const struct fmpm_delay_stereo *delay, unsigned tap)
{
    unsigned age = delay->age[tap];
    if (!age || age > delay->elapsed)
        return 0;
    unsigned line = delay->writer[tap];
    unsigned head = delay->head[line];
    unsigned index = head - age + (head < age ? delay->length[line] : 0);
    return delay->history[line][index];
}

static inline void store_line(struct fmpm_delay_stereo *delay, unsigned line, float value)
{
    unsigned length = delay->length[line];
    if (length) {
        delay->history[line][delay->head[line]] = value;
        if (++delay->head[line] == length)
            delay->head[line] = 0;
    }
}

void fmpm_delay_stereo_process(struct fmpm_delay_stereo *delay, unsigned frames, float *stereo)
{
    const struct fmpm_delay_stereo_config *cfg = delay->config;
    const float left_input = delay->right_only ? 0.0f : 1.0f;
    for (unsigned frame = 0; frame < frames; ++frame, stereo += 2) {
        float left = fmpm_effect_filter(cfg->input_filter[0], delay->filter_state[0], stereo[0]);
        float right = fmpm_effect_filter(cfg->input_filter[1], delay->filter_state[1], stereo[1]);
        float recent_left = read_tap(delay, 0), recent_right = read_tap(delay, 1);
        float tap_left = read_tap(delay, 2), tap_right = read_tap(delay, 3);

        float a = delay->previous[0] * cfg->damping[0][0] + recent_left * cfg->damping[0][1];
        float b = delay->previous[1] * cfg->damping[1][0] + recent_right * cfg->damping[1][1];
        delay->previous[0] = recent_left;
        delay->previous[1] = recent_right;
        float next_left = ((left * left_input + right * cfg->right_input[0]) + a * cfg->feedback[0][0]) +
                          b * cfg->feedback[0][1];
        float next_right = (right * cfg->right_input[1] + b * cfg->feedback[1][1]) +
                           a * cfg->feedback[1][0];
        store_line(delay, 1, next_right);
        store_line(delay, 0, next_left);
        if (delay->elapsed < delay->max_age)
            ++delay->elapsed;

        float echo_left = (recent_left * cfg->taps[0][0] + tap_left * cfg->taps[0][1]) +
                          tap_right * cfg->taps[0][2];
        float echo_right = (recent_right * cfg->taps[1][0] + tap_right * cfg->taps[1][2]) +
                           tap_left * cfg->taps[1][1];
        float direct_left = left * cfg->direct[0][0] + right * cfg->direct[0][1];
        float direct_right = right * cfg->direct[1][1] + left * cfg->direct[1][0];
        stereo[0] = echo_left + direct_left;
        stereo[1] = echo_right + direct_right;
    }
}

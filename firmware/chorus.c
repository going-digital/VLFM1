/* Sample-domain port of the recovered Yamaha SSE chorus/flanger schedule. */
#include "chorus.h"
#include "effect_filter.h"
#include "memory.h"
#include <stddef.h>

enum { REFERENCE_LENGTH = 32768, PHASE_MASK = 0x7fffff, FRACTION_MASK = 0x3fffff };

int fmpm_chorus_reset(struct fmpm_chorus *state, const struct fmpm_chorus_config *config,
                          float *ram, unsigned capacity)
{
    unsigned write[2], length[2], base[2];
    for (unsigned i = 0; i < 2; ++i) {
        if (config->write_offset[i] >= REFERENCE_LENGTH || config->read_offset[i] >= REFERENCE_LENGTH)
            return -1;
        write[i] = config->write_offset[i] & ~3u;
        unsigned read = config->read_offset[i];
        unsigned offset = config->write_offset[i];
        base[i] = read < offset + 4 ? 4 : read - offset;
        length[i] = base[i] + config->depth[i] + 1;
    }

    unsigned separation = (write[1] - write[0]) & (REFERENCE_LENGTH - 1);
    if (separation) {
        // Neither channel's oldest interpolation point may reach the other
        // writer. If it could, the original ring would no longer be separable.
        if (length[0] > separation || length[1] > REFERENCE_LENGTH - separation)
            return -1;
    } else {
        if (length[1] > length[0])
            length[0] = length[1];
        length[1] = 0;
    }
    if (!ram || length[0] + length[1] > capacity || length[0] > REFERENCE_LENGTH)
        return -1;

    if (config != &state->config)
        memcpy(&state->config, config, sizeof(*config));
    memset(&state->ram, 0, sizeof(*state) - offsetof(struct fmpm_chorus, ram));
    state->ram[0] = ram;
    state->ram[1] = ram + length[0];
    for (unsigned i = 0; i < 2; ++i) {
        state->length[i] = length[i];
        state->base_age[i] = base[i];
    }
    state->max_age = length[0] > length[1] ? length[0] : length[1];
    return 0;
}

static inline void advance_modulation(struct fmpm_chorus *state)
{
    state->phase = (state->phase + state->config.phase_increment) & PHASE_MASK;
    uint32_t phase = state->phase;
    for (unsigned channel = 0; channel < 2; ++channel) {
        uint32_t triangle = phase ^ ((phase >> 22) ? PHASE_MASK : 0);
        unsigned depth = state->config.depth[channel];
        // Exact 22-bit fraction and integer quotient without a wide multiply.
        uint32_t low = (triangle & 0xffffu) * depth;
        uint32_t high = (triangle >> 16) * depth;
        uint32_t fraction = (low & FRACTION_MASK) + ((high & 63u) << 16);
        state->age[channel] = state->base_age[channel] + (low >> 22) + (high >> 6) + (fraction >> 22);
        state->fraction[channel] = (float)(fraction & FRACTION_MASK) * 0x1p-22f;
        phase = (phase - state->config.right_phase) & PHASE_MASK;
    }
}

static inline float history_sample(const struct fmpm_chorus *state, unsigned line, unsigned age)
{
    if (age > state->elapsed)
        return 0;
    unsigned index = state->head[line] - age;
    if (state->head[line] < age)
        index += state->length[line];
    return state->ram[line][index];
}

static inline float interpolate(const struct fmpm_chorus *state, unsigned channel, unsigned line)
{
    unsigned age = state->age[channel];
    float a = history_sample(state, line, age);
    float b = history_sample(state, line, age + 1);
    return a + (b - a) * state->fraction[channel];
}

static inline void store(struct fmpm_chorus *state, unsigned line, float value)
{
    state->ram[line][state->head[line]] = value;
    if (++state->head[line] == state->length[line])
        state->head[line] = 0;
}

void fmpm_chorus_process(struct fmpm_chorus *state, unsigned frames, float *stereo)
{
    const struct fmpm_chorus_config *config = &state->config;
    unsigned right_line = state->length[1] != 0;
    for (unsigned frame = 0; frame < frames; ++frame) {
        if (!state->lane)
            advance_modulation(state);
        float left = fmpm_effect_filter(config->input_filter[0], state->filter_history[0], stereo[2 * frame]);
        float right = fmpm_effect_filter(config->input_filter[1], state->filter_history[1], stereo[2 * frame + 1]);
        float delayed_left = interpolate(state, 0, 0);
        float delayed_right = interpolate(state, 1, right_line);
        if (right_line)
            store(state, 1, right + delayed_right * config->feedback[1]);
        store(state, 0, (left + right * config->input_right) + delayed_left * config->feedback[0]);
        stereo[2 * frame] = delayed_left * config->wet[0];
        stereo[2 * frame + 1] = delayed_right * config->wet[1];
        state->lane = (state->lane + 1) & 3u;
        if (state->elapsed < state->max_age)
            ++state->elapsed;
    }
}

#include "phaser.h"

#include <stdbool.h>

#ifdef FMPM_PHASER_FLOAT
typedef float phaser_real;
#else
typedef double phaser_real;
#endif

static float filter_sample(float state[3], const float coefficients[2][3], float input, unsigned channel)
{
    const float *first = coefficients[0], *second = coefficients[1];
    phaser_real last_input = (phaser_real)first[0] * state[0];
    phaser_real current_input = (phaser_real)first[1] * input;
    phaser_real last_stage = (phaser_real)first[2] * state[1];
    phaser_real stage = channel ? (last_input + current_input) + last_stage :
                                  (last_input + last_stage) + current_input;
    float output = (float)((stage * second[1] + (phaser_real)second[2] * state[2]) +
                           (phaser_real)second[0] * state[1]);
    state[0] = input;
    state[1] = (float)stage;
    state[2] = output;
    return output;
}

enum { PHASE_MASK = 0x7fffff };

static float allpass_coefficient(uint32_t phase, float bias, float depth, bool round_fraction)
{
    uint32_t triangle = (phase & 0x400000u) ? phase ^ PHASE_MASK : phase;
    phaser_real value = (phaser_real)triangle * depth + bias;
    int whole = (int)value;
    phaser_real fraction = 1 + (value - whole);
    if (round_fraction)
        fraction = (float)fraction;
    uint32_t power = UINT32_C(1) << ((unsigned)whole & 31u);
    phaser_real scale = power == UINT32_C(0x80000000) ? (phaser_real)-2147483648.0 : (phaser_real)power;
    return (float)(1 - scale * fraction * (phaser_real)(1.0 / 256.0));
}

static void allpass(float h[6], phaser_real input, phaser_real coefficient)
{
    phaser_real first = (coefficient * h[1] + h[0]) - coefficient * input;
    /* The x87 kernel stores and reloads the second section before section 3. */
    float second = (float)((coefficient * h[2] + h[1]) - coefficient * first);
    phaser_real third = (coefficient * h[3] + h[2]) - coefficient * second;
    phaser_real fourth = (coefficient * h[4] + h[3]) - coefficient * third;
    phaser_real fifth = (coefficient * h[5] + h[4]) - coefficient * fourth;
    h[0] = (float)input;
    h[1] = (float)first;
    h[2] = second;
    h[3] = (float)third;
    h[4] = (float)fourth;
    h[5] = (float)fifth;
}

void fmpm_phaser_process(struct fmpm_phaser *state, const struct fmpm_phaser_config *config,
                         unsigned frames, float *stereo)
{
    const float *left = config->stage_pickup[0], *right = config->stage_pickup[1];
    float *hl = state->history[0], *hr = state->history[1];
    for (unsigned frame = 0; frame < frames; ++frame, stereo += 2) {
        float l = filter_sample(state->filter_state[0], config->filter[0], stereo[0], 0);
        float r = filter_sample(state->filter_state[1], config->filter[1], stereo[1], 1);
        float dry_l = l * config->dry[0], dry_r = r * config->dry[1];
        float input_l = (float)((phaser_real)r * config->input_cross + (phaser_real)l * config->input_left);
        float input_r = r * config->input_right;
        float pick_l = (float)(((phaser_real)left[1] * hl[4] + (phaser_real)left[0] * hl[3]) +
                               (phaser_real)left[2] * hl[5]);
        float pick_r = (float)(((phaser_real)right[2] * hr[5] + (phaser_real)right[1] * hr[4]) +
                               (phaser_real)right[0] * hr[3]);
        float wet_l = (float)(((phaser_real)config->wet_left[0] * pick_l +
                               (phaser_real)config->wet_left[2] * hr[4]) +
                              (phaser_real)config->wet_left[1] * hr[2]);
        float wet_r = config->wet_right * pick_r;
        state->phase = (state->phase + config->increment) & PHASE_MASK;
        uint32_t phase_r = (state->phase - config->right_phase) & PHASE_MASK;
        float k_l = allpass_coefficient(state->phase, config->lfo_bias[0], config->lfo_depth[0], true);
        float k_r = allpass_coefficient(phase_r, config->lfo_bias[1], config->lfo_depth[1], false);
        allpass(hl, ((phaser_real)pick_r * config->feedback[0][1] +
                     (phaser_real)pick_l * config->feedback[0][0]) + input_l, k_l);
        allpass(hr, ((phaser_real)pick_r * config->feedback[1][1] +
                     (phaser_real)pick_l * config->feedback[1][0]) + input_r, k_r);
        stereo[0] = dry_l + wet_l;
        stereo[1] = dry_r + wet_r;
    }
}

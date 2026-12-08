#ifndef FMPM_EFFECT_FILTER_H
#define FMPM_EFFECT_FILTER_H

/* Two one-pole sections with the rounding order used by the archived SSE effects. */
static inline float fmpm_effect_filter(const float coefficients[2][3], float state[3], float input)
{
    float high = (input * coefficients[0][1] + state[0] * coefficients[0][0]) +
                 state[1] * coefficients[0][2];
    float low = (high * coefficients[1][1] + state[1] * coefficients[1][0]) +
                state[2] * coefficients[1][2];
    state[0] = input;
    state[1] = high;
    state[2] = low;
    return low;
}

#endif

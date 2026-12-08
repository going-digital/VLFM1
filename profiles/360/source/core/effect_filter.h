#ifndef FMPM_EFFECT_FILTER_H
#define FMPM_EFFECT_FILTER_H

#if defined(FMPM_FM1) && !defined(PLAT_HOST)
#include "fm1_dsp_fp.h"
#define fmpm_effect_add(sum, a, b) fm1_add_product((sum), (a), (b))
#else
#define fmpm_effect_add(sum, a, b) ((sum) + (a) * (b))
#endif

/* Two one-pole sections with the rounding order used by the archived SSE effects. */
static inline float fmpm_effect_filter(const float coefficients[2][3], float state[3], float input)
{
    float high = fmpm_effect_add(fmpm_effect_add(input * coefficients[0][1],
                                  state[0], coefficients[0][0]), state[1], coefficients[0][2]);
    float low = fmpm_effect_add(fmpm_effect_add(high * coefficients[1][1],
                                 state[1], coefficients[1][0]), state[2], coefficients[1][2]);
    state[0] = input;
    state[1] = high;
    state[2] = low;
    return low;
}

#endif

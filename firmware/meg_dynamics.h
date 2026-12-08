#ifndef FMPM_MEG_DYNAMICS_H
#define FMPM_MEG_DYNAMICS_H

enum fmpm_meg_ratio {
    FMPM_MEG_RATIO_2,
    FMPM_MEG_RATIO_5,
    FMPM_MEG_RATIO_10,
};

struct fmpm_meg_dynamics {
    float sensitivity, threshold, attack, release;
    enum fmpm_meg_ratio ratio;
};

struct fmpm_meg_detector {
    float peak, held_peak;
    float target, previous_target, reduction;
};

static inline float fmpm_meg_saturate(float value)
{
    const float limit = 1.0f - 0x1p-23f;
    if (value > limit)
        return limit;
    if (value < -1.0f)
        return -1.0f;
    return value;
}

static inline float fmpm_meg_q24(float value)
{
    return (int)(value * 0x1p23f) * 0x1p-23f;
}

/* The input and control coefficients use the MEG's normalized sample scale. */
float fmpm_meg_gain(struct fmpm_meg_detector *state, const struct fmpm_meg_dynamics *config, float sample);

#endif

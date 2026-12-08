/* Two interpolated heads per Yamaha sawtooth, with overlapping linear fades. */
#include "pitch_change.h"

#pragma STDC FP_CONTRACT OFF

enum { PHASE_MASK = 0x3fffff, AGE_FRACTION = 0xffff };

int fmpm_pitch_change_reset(struct fmpm_pitch_change *pitch, const struct fmpm_pitch_config *config,
                            float *history, unsigned capacity)
{
    unsigned depth = config->depth[0] > config->depth[1] ? config->depth[0] : config->depth[1];
    unsigned length = config->initial_age + FMPM_PITCH_TAP_SPACING + depth + 1;
    /* Stereo presets share the same feed without feedback. The one feedback
     * profile returns the same shifting voice to both output channels. */
    if (!history || !config->initial_age || capacity < length || (config->feedback && !config->mono))
        return -1;
    *pitch = (struct fmpm_pitch_change){
        .config = config, .history = history, .length = length,
    };
    return 0;
}

static inline float read_head(const struct fmpm_pitch_change *pitch, unsigned age, uint32_t offset)
{
    age += offset >> 16;
    if (age > pitch->elapsed)
        return 0.0f;
    unsigned index = pitch->cursor + (pitch->cursor < age ? pitch->length : 0) - age;
    float near = pitch->history[index];
    float far = age == pitch->elapsed ? 0.0f : pitch->history[index ? index - 1 : pitch->length - 1];
    float fraction = (float)(offset & AGE_FRACTION) * 0x1p-16f;
    return near + (far - near) * fraction;
}

static inline int fade_weight(int weight)
{
    if (weight < 0)
        return 0;
    if (weight > 32767)
        return 32767;
    return weight;
}

/* Keep one copy of the interpolator for both voices. */
static __attribute__((noinline)) float pitch_voice(const struct fmpm_pitch_change *pitch, unsigned phase, unsigned depth)
{
    /* The MEG folds the signed ramp to control two separate fade limits.
     * Their overlap raises the sum of the two weights above unity. */
    int triangle = (int)(phase < 32768 ? phase : 65536 - phase);
    int first = fade_weight(2 * (triangle - 6144));
    int second = 32768 - fade_weight(2 * (triangle - 10240));
    unsigned age = pitch->config->initial_age;
    float a = read_head(pitch, age, phase * depth);
    float b = read_head(pitch, age + FMPM_PITCH_TAP_SPACING, (phase ^ 32768) * depth);
    return (a * first + b * second) * 0x1p-15f;
}

void fmpm_pitch_change_process(struct fmpm_pitch_change *pitch, unsigned frames, float *stereo)
{
    const struct fmpm_pitch_config *config = pitch->config;
    const float level = config->level * (32766.0f / (32768.0f * 32768.0f));
    const float feedback = config->feedback * 0x1p-15f;
    const unsigned left_xor = (config->descending & 1) ? AGE_FRACTION : 0;
    const unsigned right_xor = (config->descending & 2) ? AGE_FRACTION : 0;
    for (unsigned frame = 0; frame < frames; ++frame, stereo += 2) {
        unsigned phase = pitch->phase >> 6;
        float left = pitch_voice(pitch, phase ^ left_xor, config->depth[0]);
        unsigned right_phase = ((pitch->phase + (uint32_t)config->right_phase_offset) & PHASE_MASK) >> 6;
        float right = config->mono ? left : pitch_voice(pitch, right_phase ^ right_xor, config->depth[1]);
        float input = 0.5f * (stereo[0] + stereo[1]);
        pitch->history[pitch->cursor] = input + feedback * left;
        stereo[0] = left * level;
        stereo[1] = right * level;
        pitch->phase = (pitch->phase + config->phase_step) & PHASE_MASK;
        if (++pitch->cursor == pitch->length)
            pitch->cursor = 0;
        if (pitch->elapsed < pitch->length)
            ++pitch->elapsed;
    }
}

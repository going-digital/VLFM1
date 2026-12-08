#include "touch_wah.h"

/* The saved Yamaha Touch Wah profiles share the same MEG program.
 * The coefficient words select the envelope and the output stages. */
#define Q15(word) ((word) * (1.0f / 32768.0f))

static inline float saturate(float sample)
{
    const float positive_limit = 1.0f - 0x1p-23f;
    if (sample > positive_limit)
        return positive_limit;
    if (sample < -1.0f)
        return -1.0f;
    return sample;
}

static inline float quantize(float sample)
{
    return (int)(sample * 0x1p23f) * 0x1p-23f;
}

static inline float positive(float sample)
{
    return sample > 0.0f ? sample : 0.0f;
}

/* The MEG converts each intermediate value to Q15 before the next multiply. */
static inline float wah_integrator(float cutoff)
{
    float t = Q15((int)(cutoff * 32768.0f));
    float squared = saturate(t * cutoff);
    t = Q15((int)(squared * 32768.0f));
    return Q15((int)(saturate(Q15(0x0080) + t * squared) * 32768.0f));
}

static void process_distortion(struct fmpm_touch_wah *state, unsigned frames,
                               const float *mono, float *stereo)
{
    for (unsigned i = 0; i < frames; ++i) {
        float input = saturate(mono[i] * 0.25f);
        float pre_filter = quantize(saturate(2.0f * (Q15(0x4092) * input -
                                   Q15(0x3b07) * state->driven.input +
                                   Q15(0x3b99) * state->driven.pre_filter)));
        float pre_emphasis = quantize(saturate(4.0f * (Q15(0x3343) * pre_filter -
                                     Q15(0x24c3) * state->driven.pre_filter +
                                     Q15(0x1180) * state->driven.pre_emphasis)));
        state->driven.input = input;
        state->driven.pre_filter = pre_filter;

        /* A DC block and peak follower set the Wah cutoff. The two peak
         * states track separate release rates before the cutoff smoothing. */
        float detector = quantize(saturate(Q15(0x5a81 * 2) * pre_emphasis));
        float previous = quantize(saturate(Q15(0x5a81 * 2) * state->driven.pre_emphasis));
        float detection = quantize(saturate(Q15(0x3fe9 * 2) * (detector - previous) +
                                           Q15(0x3fd1 * 2) * state->driven.detector));
        state->driven.detector = detection;
        state->driven.pre_emphasis = pre_emphasis;
        float magnitude = quantize(saturate(Q15(0x3870 * 16) *
                                            (detection < 0.0f ? -detection : detection)));
        float peak = quantize(saturate(Q15(0x7fff) * magnitude +
                              positive(Q15(0x7fff) * state->driven.peak - magnitude)));
        float held = quantize(saturate(Q15(0x7fff) * magnitude +
                              positive(Q15(0x10) * peak - Q15(0x7fff) * magnitude +
                                       Q15(0x7ff7) * state->driven.held_peak)));
        float envelope = quantize(saturate(Q15(0x3b51) * state->driven.held_peak +
                                   Q15(0x3b52) * held + Q15(0x095d) * state->driven.envelope));
        state->driven.peak = peak;
        state->driven.held_peak = held;
        state->driven.envelope = envelope;

        float cutoff = saturate(Q15(0x33d0) + Q15(0x5000) * envelope);
        float t = wah_integrator(cutoff);

        float high = quantize(saturate(pre_emphasis - Q15(0x7fff) * state->driven.low -
                                       Q15(0x2aaa) * state->driven.band));
        float band = quantize(saturate(t * high + state->driven.band));
        state->driven.band = band;
        state->driven.low = quantize(saturate(t * band + state->driven.low));

        float wah = quantize(saturate(Q15(0x1fff * 4) * band));
        /* The drive filter takes one sample of the Wah history. Multiple
         * saturating gains provide the progressively harder clip. */
        float drive_input = quantize(saturate(Q15(0x5a82 * 2) * state->driven.wah));
        state->driven.wah = wah;
        float dc_block = quantize(saturate(Q15(0x3fe9 * 2) * (drive_input - state->driven.drive_input) +
                                           Q15(0x3fd1 * 2) * state->driven.dc_block));
        state->driven.drive_input = drive_input;
        float shaped = quantize(saturate(Q15(0x1da9 * 2) * (dc_block + state->driven.dc_block) +
                                          Q15(0x04ae * 2) * state->driven.drive_filter));
        state->driven.dc_block = dc_block;
        state->driven.drive_filter = shaped;

        float clip = quantize(saturate(4.0f * shaped));
        clip = quantize(saturate(Q15(0x0f92 * 16) * clip));
        clip = quantize(saturate(Q15(0x0f92 * 16) * clip));
        clip = quantize(saturate(Q15(0x72bd * 16) * clip));
        float slope = Q15(0x0870 * 16);
        float sum = clip;
        for (unsigned stage = 0; stage < 4; ++stage) {
            clip = quantize(saturate(slope * clip));
            sum += clip;
        }
        float clipped = quantize(Q15(0x27) * quantize(saturate(Q15(0x1999) * sum)));

        /* Post-drive filters use the two-sample histories of each stage. */
        float low = quantize(saturate(2.0f * (Q15(0x0d97) * clipped +
                                     Q15(0x1b2e) * state->driven.post_input[0] +
                                     Q15(0x0d97) * state->driven.post_input[1] +
                                     Q15(0x159e) * state->driven.post_low[0] -
                                     Q15(0x0bfa) * state->driven.post_low[1])));
        float mid = quantize(saturate(2.0f * (Q15(0x5682) * low -
                                     Q15(0x62c4) * state->driven.post_low[0] +
                                     Q15(0x14ad) * state->driven.post_low[1] +
                                     Q15(0x62c4) * state->driven.post_peak[0] -
                                     Q15(0x2b2f) * state->driven.post_peak[1])));
        float equalized = quantize(saturate(16.0f * (Q15(0x0822) * mid -
                                           Q15(0x0f8c) * state->driven.post_peak[0] +
                                           Q15(0x076e) * state->driven.post_peak[1] +
                                           Q15(0x0f8d) * state->driven.post_shelf[0] -
                                           Q15(0x078f) * state->driven.post_shelf[1])));
        state->driven.post_input[1] = state->driven.post_input[0];
        state->driven.post_input[0] = clipped;
        state->driven.post_low[1] = state->driven.post_low[0];
        state->driven.post_low[0] = low;
        state->driven.post_peak[1] = state->driven.post_peak[0];
        state->driven.post_peak[0] = mid;
        state->driven.post_shelf[1] = state->driven.post_shelf[0];
        state->driven.post_shelf[0] = equalized;
        /* Undo the measured net gain of the reference A/D insert route. */
        float output = quantize(saturate(Q15(0x59fe * 4) * equalized)) * 2.0f;
        stereo[2 * i] = stereo[2 * i + 1] = output;
    }
}

static void process_plain(struct fmpm_touch_wah *state, unsigned frames,
                          const float *mono, float *stereo)
{
    for (unsigned i = 0; i < frames; ++i) {
        float input = quantize(saturate(mono[i] * 0.25f));
        float pre_filter = quantize(saturate(2.0f * (Q15(0x3f98) * input -
                                   Q15(0x3c75) * state->plain.input +
                                   Q15(0x3c0d) * state->plain.pre_filter)));
        float pre_emphasis = quantize(saturate(4.0f * (Q15(0x2e43) * pre_filter -
                                     Q15(0x12e9) * state->plain.pre_filter +
                                     Q15(0x04a6) * state->plain.pre_emphasis)));
        state->plain.input = input;
        state->plain.pre_filter = pre_filter;

        /* The plain Wah uses a stronger detector pre-emphasis and no second
         * peak follower. Decay the held peak before smoothing the cutoff. */
        float detector = quantize(saturate(Q15(0x5a81 * 2) * pre_emphasis));
        float previous = quantize(saturate(Q15(0x5a81 * 2) * state->plain.pre_emphasis));
        float detection = quantize(saturate(Q15(0x7f84 * 2) * (detector - previous) +
                                           Q15(0x3fd1 * 2) * state->plain.detector));
        state->plain.detector = detection;
        state->plain.pre_emphasis = pre_emphasis;
        float magnitude = quantize(saturate(Q15(0x2448 * 16) *
                                            (detection < 0.0f ? -detection : detection)));
        float previous_peak = state->plain.peak;
        float peak = magnitude > previous_peak ? magnitude : previous_peak;
        state->plain.peak = quantize(Q15(0x7fff) * peak);
        float envelope = quantize(saturate(Q15(0x7f31) * (previous_peak + state->plain.peak) +
                                   Q15(0x25be) * state->plain.envelope));
        state->plain.envelope = envelope;

        float cutoff = saturate(Q15(0x1f45) + Q15(0x7fff) * envelope);
        float t = wah_integrator(cutoff);
        float high = quantize(saturate(pre_emphasis - Q15(0x7fff) * state->plain.low -
                                       Q15(0x37a6) * state->plain.band));
        float band = quantize(saturate(t * high + state->plain.band));
        state->plain.band = band;
        state->plain.low = quantize(saturate(t * band + state->plain.low));

        /* This profile returns the previous Wah sample directly. The
         * distortion return in the Yamaha program is muted. */
        float output = quantize(saturate(2.0f * state->plain.wah)) * 2.0f;
        state->plain.wah = quantize(saturate(Q15(0x1fff * 4) * band));
        stereo[2 * i] = stereo[2 * i + 1] = output;
    }
}

void fmpm_touch_wah_process(struct fmpm_touch_wah *state, const struct fmpm_touch_wah_config *config,
                           unsigned frames, const float *mono, float *stereo)
{
    if (config->distortion)
        process_distortion(state, frames, mono, stereo);
    else
        process_plain(state, frames, mono, stereo);
}

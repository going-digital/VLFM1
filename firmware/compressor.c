#include "compressor.h"

#include <stdint.h>

#pragma STDC FP_CONTRACT OFF

#define Q15(word) ((word) * (1.0f / 32768.0f))

void fmpm_compressor_controls(struct fmpm_compressor_config *config,
                              unsigned attack, unsigned threshold, unsigned output)
{
    /* Native attack and threshold words quantized at 44.1 kHz. The
     * calibrated MEG kernel uses half of the attack step. */
    static const uint16_t attack_steps[] = {
        735, 370, 247, 186, 149, 124, 106, 93, 83, 75, 62, 54, 47, 42, 38, 33, 29, 25, 22, 19,
    };
    static const uint16_t thresholds[] = {
        32767, 29193, 26008, 23170, 20643, 18390, 16384, 14596, 13004, 11585, 10321, 9195,
        8192, 7298, 6502, 5792, 5160, 4597, 4096, 3649, 3251, 2896, 2580, 2298, 2048,
        1824, 1625, 1448, 1290, 1149, 1024, 912, 812, 724, 645, 574, 512, 456, 406, 362, 322, 287, 256,
    };
    /* The H8 scales the level through a truncated intermediate coefficient.
     * These are the codes one word below the squared-level result. */
    static const uint32_t round_down[] = {0, 0x08002080, 0x06014010, 0x7c694b30};
    config->dynamics.attack = attack_steps[attack] * 0x1p-16f;
    config->dynamics.threshold = Q15(thresholds[threshold - 79]);
    /* 127² = 16384 - 255. Fold the remainder twice before the final
     * correction to keep the scaled division in 32-bit arithmetic. */
    unsigned level = output * output;
    unsigned remainder = level * 255u;
    for (unsigned i = 0; i < 2; ++i) {
        unsigned step = remainder >> 14;
        level += step;
        remainder = (remainder & 16383u) + step * 255u;
    }
    level += remainder >= 127u * 127u;
    /* Preserve the measured MEG's full-scale unity return at 127. */
    level -= (round_down[output / 32] >> (output % 32)) & 1u;
    config->output = level * 0x1p-13f;
}

void fmpm_compressor_release_ratio(struct fmpm_compressor_config *config, unsigned release, unsigned ratio)
{
    /* Measured MU2000 detector decay at 44.1 kHz. Codes 15 and
     * above share the same longest release coefficient. */
    static const uint8_t decay[] = {
        159, 106, 64, 45, 35, 29, 24, 21, 19, 16, 14, 11, 9, 7, 5, 2,
    };
    config->dynamics.release = 1.0f - Q15(decay[release < 15 ? release : 15]);
    config->dynamics.ratio = (ratio - 2u) >> 1;
}

void fmpm_compressor_process(struct fmpm_compressor *state, const struct fmpm_compressor_config *config,
                             unsigned frames, const float *mono, float *stereo)
{
    for (unsigned i = 0; i < frames; ++i) {
        float input = fmpm_meg_q24(fmpm_meg_saturate(mono[i] * 0.25f));
        float filtered = fmpm_meg_q24(fmpm_meg_saturate(Q15(0x3fe9 * 2) * (input - state->input) +
                                                        Q15(0x3fd1 * 2) * state->filtered));
        state->input = input;
        state->filtered = filtered;

        /* The audio path shares the detector's DC blocker. */
        float gain = fmpm_meg_gain(&state->detector, &config->dynamics, filtered);
        float output = fmpm_meg_q24(fmpm_meg_saturate(state->delayed * config->output));
        state->delayed = fmpm_meg_q24(fmpm_meg_saturate(4.0f * gain * filtered));
        stereo[2 * i] = stereo[2 * i + 1] = 2.0f * output;
    }
}

#undef Q15

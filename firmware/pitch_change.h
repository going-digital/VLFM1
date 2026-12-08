#ifndef FMPM_PITCH_CHANGE_H
#define FMPM_PITCH_CHANGE_H

#include <stdint.h>

enum { FMPM_PITCH_TAP_SPACING = 384 };

struct fmpm_pitch_config {
    uint16_t initial_age, depth[2], phase_step, level;
    int16_t feedback, right_phase_offset;
    uint8_t descending; /* Bit for each voice whose read age falls. */
    uint8_t mono;       /* Both returns use voice one. */
};

struct fmpm_pitch_change {
    const struct fmpm_pitch_config *config;
    float *history;
    unsigned length, cursor, elapsed;
    uint32_t phase;
};

int fmpm_pitch_change_reset(struct fmpm_pitch_change *pitch, const struct fmpm_pitch_config *config,
                            float *history, unsigned capacity);
void fmpm_pitch_change_process(struct fmpm_pitch_change *pitch, unsigned frames, float *stereo);

#endif

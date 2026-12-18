#ifndef FMPM_DELAY_STEREO_H
#define FMPM_DELAY_STEREO_H

#include <stdint.h>

struct fmpm_delay_stereo_config {
    uint32_t read_offset[4], write_offset[2]; // Feedback L/R, output L/R, write L/R.
    float input_filter[2][2][3], damping[2][2];
    float right_input[2], feedback[2][2];
    float direct[2][2], taps[2][3];
};

struct fmpm_delay_stereo {
    const struct fmpm_delay_stereo_config *config;
    float *history[2];
    unsigned length[2], head[2], age[4], writer[4], elapsed, max_age;
    const float *span_read[4];
    float *span_write[2];
    uint8_t span_cursor, span_end;
    float filter_state[2][3], previous[2];
    unsigned right_only;
};

/* Compact playback of the archived software's four-sample-rounded schedule.
 * Keep config resident. Live histories share the caller's storage. */
int fmpm_delay_stereo_reset(struct fmpm_delay_stereo *delay, const struct fmpm_delay_stereo_config *config,
                            float *history, unsigned capacity);
int fmpm_delay_stereo_parameters(struct fmpm_delay_stereo_config *config, const uint8_t *variation,
                                  const float dry[2], const float wet[2]);
void fmpm_delay_stereo_process(struct fmpm_delay_stereo *delay, unsigned frames, float *stereo);

#endif

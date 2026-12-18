#ifndef FMPM_DELAY_LR_H
#define FMPM_DELAY_LR_H

#include <stdint.h>

struct fmpm_delay_lr_config {
    // Delay L/C/R uses feedback_age[1] for its right output and output_age[1]
    // for its center output, with no second feedback path.
    uint16_t feedback_age[2], output_age[2];
    // One high-pass and one low-pass section per input channel. Each triple
    // weights previous input, current input and previous output, in that order.
    float input_filter[2][2][3];
    float feedback_filter[2][2];
    float input_right;
    float feedback_gain[2];
    float direct[2][2]; // left and right input for each output
    float taps[2][3];   // same-side feedback tap, left output tap, right output tap
};

struct fmpm_delay_lr {
    struct fmpm_delay_lr_config config;
    float *ram, *ram_tail;
    unsigned length, split, head, elapsed;
    float filter_history[2][3], previous_feedback[2];
};

enum { FMPM_DELAY_LR_NATIVE_WORDS = 56 };
enum { FMPM_DELAY_LCR = 5, FMPM_DELAY_LR = 6, FMPM_DELAY_ECHO = 7, FMPM_DELAY_CROSS = 8 };

void fmpm_delay_mix_codes(unsigned balance, uint8_t codes[2]);
int fmpm_delay_input_filters(float filter[2][3], unsigned highpass, unsigned lowpass);

/* Load the input and feedback filters from the native coefficient upload.
 * Tap ages and the stereo mixer are configured separately. */
void fmpm_delay_lr_native_filters(struct fmpm_delay_lr_config *config,
                                  const uint16_t words[FMPM_DELAY_LR_NATIVE_WORDS]);
void fmpm_delay_lcr_native_filters(struct fmpm_delay_lr_config *config,
                                   const uint16_t words[FMPM_DELAY_LR_NATIVE_WORDS], const float wet[2]);

/* Decode the Yamaha Variation block (starting at the type bytes). */
int fmpm_delay_lr_parameters(struct fmpm_delay_lr_config *config, const uint8_t *variation,
                              const float dry[2], const float wet[2]);

/* Uses one float per frame of the longest of the four delays. The host delay
 * program writes the right lane first and the left lane overwrites it.
 * Every tap must lie outside the group currently being written. */
int fmpm_delay_lr_reset(struct fmpm_delay_lr *delay, const struct fmpm_delay_lr_config *config,
                        float *ram, unsigned capacity);
int fmpm_delay_lr_reset_split(struct fmpm_delay_lr *delay, const struct fmpm_delay_lr_config *config,
                              float *ram, unsigned capacity, float *tail, unsigned tail_capacity);
void fmpm_delay_lr_process(struct fmpm_delay_lr *delay, unsigned frames, float *stereo);

#endif

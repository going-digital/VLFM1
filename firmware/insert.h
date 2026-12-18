#ifndef FMPM_INSERT_H
#define FMPM_INSERT_H

#include <stdbool.h>
#include <stdint.h>

enum { FMPM_INSERT_FIRST_COEFFICIENT = 0x6d, FMPM_INSERT_COEFFICIENTS = 0xb3 - 0x6d + 1 };

struct fmpm_insert {
    float history[9];
};

/* Interleaved stereo, in the Yamaha software reference's PCM units.
 * Coefficients are its lane-zero floats from slots 0x6d through 0xb3.
 * Initialize the history to zero when changing the insert configuration. */
void fmpm_insert_process(struct fmpm_insert *insert, const float coefficients[FMPM_INSERT_COEFFICIENTS],
                         bool nonlinear, unsigned frames, float *stereo);

enum { FMPM_NATIVE_INSERT_WORDS = 24, FMPM_NATIVE_CHORUS_WORDS = 56 };

struct fmpm_insert_eq {
    float low[3];
    float mid[5];
    float high[3];
    float delay[4];
};

/* Decode Yamaha's mono 3-band EQ upload at slots 0x88 through 0x9f.
 * This is the filter cascade alone. The caller supplies mono samples. */
void fmpm_insert_eq_init(struct fmpm_insert_eq *eq, const uint16_t words[FMPM_NATIVE_INSERT_WORDS]);
struct fmpm_eq_tables {
    float tangent[55], gain[13];
    const uint32_t *corrections;
    unsigned correction_count;
};
/* Seven Yamaha mono EQ parameters in their wire order. */
bool fmpm_native_eq_words(const struct fmpm_eq_tables *tables, const uint8_t parameters[7],
                          uint16_t words[FMPM_NATIVE_INSERT_WORDS]);
/* Chorus, Celeste and Flanger store the three bands in the same cascade
 * format with a different slot layout and high-shelf scale. */
bool fmpm_native_stereo_eq_words(const struct fmpm_eq_tables *tables, const uint8_t parameters[7],
                                 uint16_t words[FMPM_NATIVE_CHORUS_WORDS]);
void fmpm_chorus_eq_init(struct fmpm_insert_eq *eq, const uint16_t words[FMPM_NATIVE_CHORUS_WORDS]);
void fmpm_insert_eq_process_stereo(struct fmpm_insert_eq eq[2], unsigned frames, float *stereo);
void fmpm_insert_eq_process(struct fmpm_insert_eq *eq, unsigned frames, float *mono);

struct fmpm_insert_drive_filter {
    float low[3], mid[5], lowpass[5], delay[5];
};

/* Linear part of the native distortion and overdrive inserts. Words start
 * at 0x88 in the distortion slot or 0x70 in the Variation slot. */
void fmpm_insert_drive_filter_init(struct fmpm_insert_drive_filter *filter,
                                    const uint16_t words[FMPM_NATIVE_INSERT_WORDS]);
void fmpm_insert_drive_filter_process(struct fmpm_insert_drive_filter *filter,
                                       unsigned frames, float *mono);

struct fmpm_meg_drive_config {
    uint16_t drive_gain, output_gain;
    bool distortion;
};

struct fmpm_insert_drive {
    struct fmpm_insert_drive_filter filter;
    union {
        float shape[FMPM_INSERT_COEFFICIENTS];
        struct {
            float drive_gain, output_gain;
            float highpass_gain, highpass_feedback;
            float prefilter_gain, prefilter_feedback;
            float input, highpass, prefilter;
        } meg;
    };
    float dry, wet;
    bool use_meg;
};

/* Use the archived software shaper with the native two drive gains, output
 * compensation, filters and dry/wet levels. Samples are normalized floats. */
void fmpm_insert_drive_init(struct fmpm_insert_drive *drive,
                            const uint16_t words[FMPM_NATIVE_INSERT_WORDS],
                            const float shape[FMPM_INSERT_COEFFICIENTS], float dry, float wet);
void fmpm_meg_drive_parameters(unsigned drive, unsigned output, uint16_t *drive_word, uint16_t *output_word);
void fmpm_insert_drive_init_meg(struct fmpm_insert_drive *drive,
                               const uint16_t words[FMPM_NATIVE_INSERT_WORDS],
                               const struct fmpm_meg_drive_config *config, float dry, float wet);
void fmpm_insert_drive_process(struct fmpm_insert_drive *drive, unsigned frames, float *mono);

enum { FMPM_AMP_INPUT_WORDS = 5, FMPM_AMP_SHAPE_COEFFICIENTS = 11 };

struct fmpm_amp_filters {
    float input[5], cutoff[5], cabinet[5], shelf[3];
    float state[7];
};

struct fmpm_meg_amp_config {
    uint16_t drive_gain, output_gain;
    bool tube, precise;
};

struct fmpm_meg_amp {
    float drive_gain, output_gain;
    float highpass_gain, highpass_zero, highpass_feedback;
    float prefilter_gain, prefilter_zero, prefilter_feedback;
    float dry_input, highpass_delay, prefilter_delay, prefiltered;
    float gate_peak, gate_envelope, gate_target, gate_delay;
};

struct fmpm_amp {
    struct fmpm_amp_filters filters;
    union {
        float shape[FMPM_INSERT_COEFFICIENTS];
        struct fmpm_meg_amp meg;
    };
    float dry, wet;
    bool use_meg, precise;
};

void fmpm_amp_filters_init(struct fmpm_amp_filters *filters,
                           const uint16_t input[FMPM_AMP_INPUT_WORDS],
                           const uint16_t words[FMPM_NATIVE_INSERT_WORDS]);
/* Measure the linear path through the amp sections. */
void fmpm_amp_filters_process(struct fmpm_amp_filters *filters, unsigned frames, float *mono);
void fmpm_amp_init(struct fmpm_amp *amp, const uint16_t input[FMPM_AMP_INPUT_WORDS],
                   const uint16_t words[FMPM_NATIVE_INSERT_WORDS],
                   const float shape[FMPM_AMP_SHAPE_COEFFICIENTS], float dry, float wet);
void fmpm_amp_init_meg(struct fmpm_amp *amp, const uint16_t input[FMPM_AMP_INPUT_WORDS],
                       const uint16_t words[FMPM_NATIVE_INSERT_WORDS],
                       const struct fmpm_meg_amp_config *config, float dry, float wet);
void fmpm_amp_process(struct fmpm_amp *amp, unsigned frames, float *mono);

#endif

#ifndef FMPM_DSP_H
#define FMPM_DSP_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    FMPM_DSP_COEFFICIENT_BASE = 0x937c0,
    FMPM_DSP_INIT_BYTES = 5848,
    FMPM_DSP_POST_BYTES = 96,
    FMPM_DSP_INITIAL_PREFIX = 0x94dc8 - FMPM_DSP_COEFFICIENT_BASE,
};
#if defined(FMPM_RENDER_PIPELINE) && FMPM_RENDER_PIPELINE
enum { FMPM_DSP_PACKED_BYTES = 2 * 8192 };
#else
/* Keep the ROM address space for the standalone DSP state comparison. */
enum { FMPM_DSP_PACKED_BYTES = 0 };
#endif
#if FMPM_TONE_OPTIMISATIONS
enum {
    FMPM_DSP_TONE_LATCHES = FMPM_DSP_INIT_BYTES - FMPM_DSP_INITIAL_PREFIX + FMPM_DSP_POST_BYTES,
    FMPM_DSP_POST_LATCHES = 0xaef6c - 0xaeef8,
    FMPM_DSP_NEAR_BYTES = FMPM_DSP_TONE_LATCHES + FMPM_DSP_POST_LATCHES,
};
#else
enum { FMPM_DSP_NEAR_BYTES = 0 };
#endif
enum {
    FMPM_DSP_START = FMPM_DSP_COEFFICIENT_BASE - FMPM_DSP_NEAR_BYTES,
    FMPM_DSP_END = 0xaef6c - FMPM_DSP_PACKED_BYTES - FMPM_DSP_NEAR_BYTES,
};
enum { FMPM_DSP_PARAMETER_COUNT = 166 };

struct fmpm_dsp {
    _Alignas(uint32_t) uint8_t memory[FMPM_DSP_END - FMPM_DSP_START];
    bool failed, skip_smoothing, blended_period_valid;
    uint8_t moving_smoother_pairs;
    unsigned mode;
#if defined(FMPM_COMPENSATED_DSP) && !defined(FMPM_FM1)
    uint32_t blended_period_inputs[9];
#endif
    bool history_dirty, string_resonator, transition_timing;
};

struct fmpm_string_resonator {
    uint16_t delay[4], decay[4], low_input[4], low_pole[4], weight[4];
    uint16_t phase[2], wet, dry;
};

/* The caller owns one persistent voice. Initial and post are the recovered
 * synthesis_data.bin and post_data.bin initial state fragments. */
int fmpm_dsp_reset(struct fmpm_dsp *voice, unsigned mode, const uint8_t initial[FMPM_DSP_INIT_BYTES],
                   const uint8_t post[FMPM_DSP_POST_BYTES]);
/* Reload an initialized voice. Sample rendering is what makes its delay history dirty. */
int fmpm_dsp_reload(struct fmpm_dsp *voice, unsigned mode, const uint8_t initial[FMPM_DSP_INIT_BYTES],
                    const uint8_t post[FMPM_DSP_POST_BYTES]);
int fmpm_dsp_parameter(struct fmpm_dsp *voice, unsigned index, float value, bool target);
/* The selected and modulation routes are the two zero-based preset fields. */
int fmpm_dsp_route(struct fmpm_dsp *voice, unsigned selected, unsigned modulation);
void fmpm_dsp_string_resonator(struct fmpm_dsp *voice, const struct fmpm_string_resonator *config);
void fmpm_dsp_transition_speeds(struct fmpm_dsp *voice, float crossfade, float interpolation);
int fmpm_dsp_reset_selector(struct fmpm_dsp *voice, unsigned selector, bool enabled);
void fmpm_dsp_clear_waveguide_history(struct fmpm_dsp *voice);

/* The idle pressure state that shapes a fresh StoneHng attack. */
struct fmpm_dsp_attack_seed {
    uint32_t graham_argument, pressure_input_gain, smoother_entry;
};
struct fmpm_dsp_attack_seed fmpm_dsp_attack_seed(struct fmpm_dsp *voice);
void fmpm_dsp_restore_attack_seed(struct fmpm_dsp *voice, const struct fmpm_dsp_attack_seed *seed);
/* The cursor descends once per frame. The separate stages also support DSP tests. */
int fmpm_dsp_sample(struct fmpm_dsp *voice, uint32_t cursor, float *sample);
int fmpm_dsp_post(struct fmpm_dsp *voice, uint32_t cursor, float raw, float *sample);
int fmpm_dsp_render_frame(struct fmpm_dsp *voice, uint32_t cursor, float *sample);

#ifdef FMPM_RENDER_PIPELINE
/* Snapshot the per-sample latches before the tone kernel advances them. */
struct fmpm_post_input {
    float raw, selected, auxiliary;
    uint32_t string_source;
};
int fmpm_dsp_tone_batch(struct fmpm_dsp *v, uint32_t cursor, struct fmpm_post_input *post, unsigned count);
int fmpm_dsp_post_batch(struct fmpm_dsp *v, uint32_t cursor, const struct fmpm_post_input *post,
                         unsigned count, float *mono);
void fmpm_dsp_pressure_ram(void *memory, unsigned bytes);
#endif

#endif

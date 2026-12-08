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

#if FMPM_NOISE_WORKER
enum { FMPM_NOISE_PREVIEW_FRAMES = 16, FMPM_NOISE_PREVIEW_STEP = 2, FMPM_NOISE_MEMO_SLOTS = 32 };
struct fmpm_noise_map {
    uint32_t input, gain, offset, result;
    bool valid;
};
struct fmpm_noise_frame {
    uint64_t filtered;
    uint32_t drive, gate;
};
struct fmpm_noise_latches {
    uint64_t feedback;
    uint32_t lo, hi, ramp, drive, phase, gate, reset;
};
struct fmpm_noise_state {
    struct fmpm_noise_latches latches;
    uint32_t parameters[13];
#if FMPM_Q31_NOISE
    int32_t feedback_q23, offset_q23;
#endif
};
struct fmpm_noise_preview {
    volatile unsigned ready;
    unsigned count;
    bool changes;
    uint8_t preview_taps, endpoint_taps, tap_first;
    uint8_t tap_until[4];
    uint32_t cursor;
    uint32_t returns[FMPM_NOISE_PREVIEW_FRAMES][4];
    struct fmpm_noise_state state;
    uint32_t next[FMPM_NOISE_PREVIEW_FRAMES];
    uint8_t change[FMPM_NOISE_PREVIEW_FRAMES];
    struct fmpm_noise_frame frames[FMPM_NOISE_PREVIEW_FRAMES];
    struct fmpm_noise_latches first_checkpoint;
    struct fmpm_noise_latches checkpoints[FMPM_NOISE_PREVIEW_FRAMES / FMPM_NOISE_PREVIEW_STEP];
};
#endif

struct fmpm_pressure_output {
    uint64_t driver;
    uint32_t primary, scaled, half;
    uint32_t primary_gain, scaled_gain, half_gain, driver_gain;
};
enum { FMPM_PRESSURE_MEMO_SLOTS = 8 };

struct fmpm_pressure_shape_entry {
    uint64_t force, bias;
    uint32_t shape, force_gain, bias_gain, bias_offset;
    bool valid;
};
struct fmpm_parent_collision_entry {
    uint64_t collision;
    uint32_t offset, cutoff, lip_gain;
    bool valid;
};

struct fmpm_dsp {
    _Alignas(uint32_t) uint8_t memory[FMPM_DSP_END - FMPM_DSP_START];
    bool failed, skip_smoothing, blended_period_valid;
    uint8_t moving_smoother_pairs;
    uint16_t stationary_fast_smoother;
    uint32_t stationary_smoother[(FMPM_DSP_PARAMETER_COUNT + 31u) / 32u];
    unsigned mode;
#if defined(FMPM_COMPENSATED_DSP) && !defined(FMPM_FM1)
    uint32_t blended_period_inputs[9];
#endif
#if FMPM_NOISE_WORKER
    struct fmpm_noise_preview *noise_preview;
    uint8_t noise_frame, noise_ready;
    bool noise_used;
    struct fmpm_noise_map noise_shape[FMPM_NOISE_MEMO_SLOTS], noise_scale[FMPM_NOISE_MEMO_SLOTS];
#endif
    uint8_t batch_output_mask;
    bool defer_pressure_output;
    struct fmpm_pressure_output *pressure_output;
    bool history_dirty, string_resonator, transition_timing;
    struct fmpm_pressure_shape_entry shape_memo[FMPM_PRESSURE_MEMO_SLOTS];
    struct fmpm_parent_collision_entry collision_memo[FMPM_PRESSURE_MEMO_SLOTS];
    bool dormant_parent, dormant_dc;
    bool allow_dormant_history;
#if FMPM_TONE_OPTIMISATIONS
    bool fourth_zero, indexed_preview, bounded_waveguides;
    bool period_lanes_valid;
    uint32_t period_inputs[2][4];
#endif
};

#if FMPM_NOISE_WORKER
bool fmpm_dsp_preview_noise(struct fmpm_dsp *v, struct fmpm_noise_preview *job, unsigned count, uint32_t cursor);
void fmpm_dsp_compute_noise(struct fmpm_dsp *v, struct fmpm_noise_preview *job);
void fmpm_dsp_commit_noise(struct fmpm_dsp *v, const struct fmpm_noise_preview *job);
#endif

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
    uint8_t routing, mixed_on_worker;
    struct fmpm_pressure_output pressure_output;
};
int fmpm_dsp_tone_batch(struct fmpm_dsp *v, uint32_t cursor, struct fmpm_post_input *post, unsigned count);
int fmpm_dsp_post_batch(struct fmpm_dsp *v, uint32_t cursor, struct fmpm_post_input *post,
                         unsigned count, float *mono);
#if defined(FM1B_CACHE_RAM) && FM1B_CACHE_RAM >= 7
void fmpm_dsp_pressure_ram(void *memory, unsigned bytes);
#endif
#endif

#endif

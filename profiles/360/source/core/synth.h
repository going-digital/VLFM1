#ifndef FMPM_SYNTH_H
#define FMPM_SYNTH_H

#include "performance.h"
#include "voice_motion.h"

enum { FMPM_SAMPLE_RATE = 44100, FMPM_CONTROL_RATE = 200 };

/* Approximate a one-pole step at the FM-1 sample rate using the Yamaha
 * Expert Editor time scale and the VL70-m's even-byte register granularity. */
float fmpm_transition_step(const struct fmpm_envelope_tables *tables, unsigned value, unsigned maximum);

struct fmpm_synth_tables {
    struct fmpm_preset_tables presets;
    struct fmpm_envelope_tables envelopes;
    struct fmpm_coefficient_tables coefficients;
    struct fmpm_modulation_tables modulation;
    struct fmpm_pitch_tables pitch;
    struct fmpm_lfo_tables lfo;
    struct fmpm_voice_tables voice;
    struct fmpm_motion_tables motion;
    struct fmpm_resonator_tables resonator;
};

struct fmpm_synth_assets {
    struct fmpm_voice_sources voice;
    const struct fmpm_coefficient_tables *coefficients;
    const struct fmpm_pitch_tables *pitch;
    const struct fmpm_lfo_tables *lfo;
    const struct fmpm_motion_tables *motion;
    const struct fmpm_resonator_tables *resonator;
    const uint8_t *initial, *post, *bank;
    size_t bank_size;
};

struct fmpm_synth_control {
    struct fmpm_envelope pressure, amplitude;
    struct fmpm_envelope_config pressure_config, amplitude_config;
    struct fmpm_pitch_envelope pitch_envelope;
    struct fmpm_vibrato vibrato;
    struct fmpm_pitch_modulation pitch_modulation;
    struct fmpm_vibrato_output modulation;
    struct fmpm_modulation_sources sources;
    struct fmpm_pitch_base pitch_base;
    struct fmpm_voice_bank voice_bank;
    struct fmpm_waveguide_bank waveguide_bank;
    struct fmpm_child_reed child;
    struct fmpm_motion_bank motion;
    struct fmpm_eq_settings eq[5];
    uint32_t eq_words[5][5];
    uint16_t setup[FMPM_SETUP_WRITES], previous[8], filter_previous;
    int32_t throat_previous;
    int16_t delay_embouchure, previous_embouchure;
    uint8_t key, event_key, lane, previous_lane, amplitude_gain;
    uint8_t eq_valid, eq_host_valid, eq_post_valid, previous_valid;
    uint8_t setup_inputs[6];
    bool started, gate, portamento, setup_valid, filter_valid, soft_pedal;
};

struct fmpm_synth {
    struct fmpm_dsp dsp;
    struct fmpm_performance performance;
    struct fmpm_synth_control control;
    struct fmpm_dsp_attack_seed attack_seed;
    const struct fmpm_synth_assets *assets;
    uint32_t cursor, phase;
};

struct fmpm_synth_assets fmpm_synth_assets(const struct fmpm_synth_tables *tables,
                                          const uint8_t *initial, const uint8_t *post,
                                          const uint8_t *bank, size_t bank_size);

/* Run all methods from the audio owner or before audio starts.
 * The caller supplies patch scratch for initialization and events that can
 * select a program. A performance patch cache replaces scratch after init.
 * Results: 0 success, 1 unsupported program, -1 internal failure. */
int fmpm_synth_init(struct fmpm_synth *synth, const struct fmpm_synth_assets *assets,
                    uint8_t scratch[FMPM_PATCH_GROUP_BYTES]);
int fmpm_synth_select(struct fmpm_synth *synth, unsigned bank, unsigned program,
                      uint8_t scratch[FMPM_PATCH_GROUP_BYTES]);
/* Replace the current voice with a decoded record and reset articulation. */
int fmpm_synth_replace_voice(struct fmpm_synth *synth, const uint8_t record[FMPM_PATCH_BYTES]);
int fmpm_synth_apply_current(struct fmpm_synth *synth, const struct fmpm_preset *preset);
int fmpm_synth_preview_parts(struct fmpm_synth *synth, const uint8_t *common,
                             const uint8_t *element, const uint8_t *controls, const struct fmpm_voice_overrides *edit);
int fmpm_synth_preview_voice(struct fmpm_synth *synth, const uint8_t record[FMPM_PATCH_BYTES],
                             const struct fmpm_voice_overrides *edit);
/* Remove a disconnected input's notes even while the pedal is down. */
int fmpm_synth_discard_notes(struct fmpm_synth *synth, const uint32_t notes[4]);
int fmpm_synth_keyboard_note(struct fmpm_synth *synth, uint8_t key, uint8_t velocity, bool velocity_breath);
/* Dispatch a validated or locally generated control change. */
int fmpm_synth_control_change(struct fmpm_synth *synth, uint8_t controller, uint8_t value);
void fmpm_synth_voice_edit(struct fmpm_synth *synth, struct fmpm_voice_edit edit);
int fmpm_synth_message(struct fmpm_synth *synth, uint8_t status, uint8_t first, uint8_t second,
                       uint8_t scratch[FMPM_PATCH_GROUP_BYTES]);
int fmpm_synth_byte(struct fmpm_synth *synth, struct fmpm_midi_parser *parser, uint8_t byte,
                    uint8_t scratch[FMPM_PATCH_GROUP_BYTES]);
int fmpm_synth_render(struct fmpm_synth *synth, float *output, size_t frames);

#ifdef FMPM_RENDER_PIPELINE
#if FMPM_NOISE_WORKER
int fmpm_synth_render_epoch(struct fmpm_synth *synth);
/* At a pending tick, prepare reads controls only. Commit changes the DSP. */
int fmpm_synth_prepare_epoch(struct fmpm_synth *synth);
int fmpm_synth_commit_epoch(struct fmpm_synth *synth, int pressure);
#endif
int fmpm_synth_render_tone(struct fmpm_synth *synth, struct fmpm_post_input *out, unsigned frames);
#endif
#endif

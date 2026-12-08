#ifndef FMPM_MODULATION_H
#define FMPM_MODULATION_H

#include "control_math.h"

struct fmpm_lfo_tables {
    uint8_t increment[1365][2];
    uint8_t waveform[4096];
    uint8_t speed[128][2];
    uint8_t depth[128][2], delay[128];
    uint8_t filter_depth[23][2];
};

struct fmpm_pitch_envelope {
    int32_t level, targets[4], peak;
    int16_t hold, rates[4];
    uint8_t stage;
    bool inverted;
};
struct fmpm_pitch_modulation { int16_t pitch, embouchure; };

struct fmpm_vibrato {
    int32_t level, target;
    int16_t delay, remaining, rate;
    uint16_t phase;
    uint8_t stage;
};
struct fmpm_vibrato_output {
    int16_t pitch, embouchure, waveform;
    uint8_t pressure, amount;
};
struct fmpm_modulation_sources { int16_t wheel, aftertouch, assignable, bend; };

struct fmpm_modulation_sources fmpm_read_sources(const struct fmpm_preset *preset, const uint8_t sources[128]);
int fmpm_pitch_envelope_init(struct fmpm_pitch_envelope *env, const struct fmpm_preset *preset,
                             const struct fmpm_preset_tables *presets,
                             const struct fmpm_envelope_tables *envelopes, uint8_t key, uint8_t velocity);
struct fmpm_pitch_modulation fmpm_pitch_envelope_step(struct fmpm_pitch_envelope *env,
                                                      const struct fmpm_preset *preset);
void fmpm_pitch_envelope_release(struct fmpm_pitch_envelope *env);
int fmpm_vibrato_init(struct fmpm_vibrato *state, const struct fmpm_preset *preset,
                      const struct fmpm_preset_tables *presets, const struct fmpm_envelope_tables *envelopes,
                      const struct fmpm_lfo_tables *tables, uint8_t key);
int fmpm_vibrato_step(struct fmpm_vibrato *state, const struct fmpm_preset *preset,
                      const struct fmpm_preset_tables *presets, const struct fmpm_lfo_tables *tables,
                      uint8_t key, struct fmpm_modulation_sources sources, struct fmpm_vibrato_output *output);
void fmpm_vibrato_release(struct fmpm_vibrato *state);
int16_t fmpm_resonator_envelope(const struct fmpm_preset *preset, int32_t level);
int fmpm_resonator_cutoff(const struct fmpm_preset *preset, const struct fmpm_preset_tables *presets,
                          const struct fmpm_envelope_tables *envelopes, const struct fmpm_lfo_tables *tables,
                          const struct fmpm_modulation_tables *controls, uint8_t key, int16_t fine,
                          const uint8_t sources[128], int16_t waveform, int16_t envelope, bool soft_pedal, uint16_t *word);

#endif

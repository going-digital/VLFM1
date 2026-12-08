#ifndef FMPM_VOICE_CONTROL_H
#define FMPM_VOICE_CONTROL_H

#include "modulation.h"

enum { FMPM_VOICE_WRITES = 48, FMPM_SETUP_WRITES = 9 };

struct fmpm_voice_tables {
    uint8_t attenuation_floor[128][2];
    uint8_t frequency[128][2];
    uint8_t noise[23][4];
    uint8_t log_period[1024][2];
};

struct fmpm_voice_context {
    uint8_t key, event_key, pressure;
    uint16_t driver_gain;
    int16_t embouchure, vibrato_pitch, envelope_pitch;
};

struct fmpm_voice_bank {
    uint64_t valid;
    uint16_t previous[FMPM_VOICE_WRITES];
    uint8_t mode;
    bool cache_static_curves, static_curves_valid;
    uint8_t cached_key, cached_event_key, cached_resonance;
    uint8_t reed_key;
    bool reed_curves_valid;
    int16_t reed_bow, reed_length, reed_mid[4], reed_slope[4];
};

struct fmpm_voice_sources {
    const struct fmpm_preset_tables *presets;
    const struct fmpm_envelope_tables *envelopes;
    const struct fmpm_modulation_tables *modulation;
    const struct fmpm_voice_tables *voice;
};

struct fmpm_resonator_tables {
    uint8_t logarithm[257][2];
};

void fmpm_string_resonator_config(struct fmpm_string_resonator *config, const uint8_t *element,
                                 const struct fmpm_voice_sources *tables,
                                 const struct fmpm_resonator_tables *resonator);

int fmpm_voice_writes(struct fmpm_voice_bank *bank, const struct fmpm_preset *preset,
                       const struct fmpm_voice_sources *tables, const uint8_t sources[128],
                       struct fmpm_voice_context context, bool note_on, bool include_reed,
                       struct fmpm_coefficient_write output[FMPM_VOICE_WRITES]);
int fmpm_setup_writes(const struct fmpm_preset *preset, const struct fmpm_voice_sources *tables,
                      struct fmpm_coefficient_write output[FMPM_SETUP_WRITES]);
int fmpm_excitation_writes(const struct fmpm_preset *preset, const struct fmpm_voice_sources *tables,
                           uint8_t key, uint8_t velocity, int16_t embouchure, int16_t fine,
                           struct fmpm_coefficient_write output[4]);
uint16_t fmpm_log_period(const struct fmpm_voice_tables *tables, uint16_t value);
int16_t fmpm_reed_position(const struct fmpm_preset *preset, const struct fmpm_modulation_tables *tables,
                           const uint8_t sources[128], int16_t vibrato_pitch, int16_t envelope_pitch);

#endif

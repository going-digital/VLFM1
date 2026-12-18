#ifndef FMPM_PERFORMANCE_H
#define FMPM_PERFORMANCE_H

#include <stdbool.h>
#include "custom_voice.h"
#include "internal_voice.h"

/* Give each incoming MIDI port its own parser so running status remains local. */
struct fmpm_midi_parser {
    uint8_t status, used, data[2];
};

enum fmpm_event_type {
    FMPM_NONE, FMPM_NOTE, FMPM_RELEASE, FMPM_SILENCE, FMPM_CONTROL, FMPM_RESET_CONTROLS,
    FMPM_PATCH, FMPM_INVALID_PATCH
};

enum fmpm_channel_action { FMPM_CHANNEL_UNCHANGED, FMPM_CHANNEL_RELEASE, FMPM_CHANNEL_SILENCE };

struct fmpm_event {
    enum fmpm_event_type type;
    /* NOTE uses all pitch fields. CONTROL uses source and value. */
    int16_t detune;
    uint8_t midi_key, event_key, model_key, velocity, source, value, part_parameter;
    bool retrigger, release, portamento;
};

struct fmpm_xg_voice {
    uint8_t program, alternate_mask, factory[8];
};

enum fmpm_breath_mode { FMPM_BREATH_WIND, FMPM_BREATH_VELOCITY, FMPM_BREATH_TOUCH };

struct fmpm_performance {
    struct fmpm_preset preset;
    const struct fmpm_preset_tables *tables;
    const uint8_t *bank_data;
    size_t bank_size;
    struct fmpm_patch_cache *patch_cache;
    const struct fmpm_xg_voice *xg_voices;
    /* The caller owns the slot pointers and their records. A null entry is empty. */
    const uint8_t *const *custom_voices;
    bool factory_custom;
    const struct fmpm_internal_voice *const *internal_groups;
    const uint8_t *internal_factory;
    uint32_t held[4];
    uint32_t note_random, touch_generation;
    uint8_t note_pan;
    uint8_t sources[128];
    uint8_t rpn[2], nrpn[2], rpn_seen, nrpn_seen, parameter_kind;
    int8_t fine_tuning, coarse_tuning, system_transpose;
    int16_t master_tuning; /* tenths of a cent, persisted by the application */
    uint8_t receive_channel, bank, program, master_volume;
    uint8_t active_note, velocity, xg_voice_count;
    uint8_t custom_edit_mask, custom_model_options_mask;
    uint8_t breath_mode, breath_velocity_depth, breath_velocity_offset;
    bool overrides_active, xg_mode;
};

enum { FMPM_SOURCE_CHANNEL_PRESSURE = 96, FMPM_SOURCE_BEND_MSB = 98, FMPM_SOURCE_BEND_LSB = 99 };
enum { FMPM_RECEIVE_BEND = 0x29, FMPM_RECEIVE_PRESSURE = 0x2a, FMPM_RECEIVE_PROGRAM = 0x2b,
       FMPM_RECEIVE_CC = 0x2c, FMPM_RECEIVE_NOTES = 0x2e, FMPM_RECEIVE_MODULATION = 0x31,
       FMPM_RECEIVE_EXPRESSION = 0x34, FMPM_RECEIVE_HOLD = 0x35,
       FMPM_RECEIVE_BANK = 0x39 };

/* The H8 checks the incoming key before transposition and only on Note On. */
static inline bool fmpm_midi_note_allowed(const struct fmpm_preset *preset, uint8_t key, uint8_t velocity)
{
    return preset->part[FMPM_RECEIVE_NOTES] != 0 &&
        (velocity == 0 || (key >= preset->part[0x0f] && key <= preset->part[0x10]));
}

/* Source-only updates from already validated MIDI or panel controls. */
static inline void fmpm_performance_set_source(struct fmpm_performance *state, unsigned index, uint8_t value)
{
    state->sources[index] = value;
}

static inline void fmpm_performance_set_bend(struct fmpm_performance *state, uint8_t lsb, uint8_t msb)
{
    fmpm_performance_set_source(state, FMPM_SOURCE_BEND_LSB, lsb);
    fmpm_performance_set_source(state, FMPM_SOURCE_BEND_MSB, msb);
}

int fmpm_performance_init(struct fmpm_performance *state,
                          const struct fmpm_preset_tables *tables,
                          const uint8_t *bank_data, size_t bank_size,
                          uint8_t scratch[FMPM_PATCH_GROUP_BYTES]);
/* Attach after initialization. The audio owner reserves this storage for one
 * performance instance, and patch selection uses it in place of raw scratch. */
const struct fmpm_internal_voice *fmpm_performance_internal(const struct fmpm_performance *state, unsigned slot,
                                                            struct fmpm_internal_voice *factory);
bool fmpm_custom_model_available(const struct fmpm_performance *state, unsigned program);
int fmpm_factory_custom_program(unsigned slot);
const uint8_t *fmpm_performance_voice_record(struct fmpm_performance *state, unsigned bank, unsigned program,
                                             uint8_t scratch[FMPM_PATCH_GROUP_BYTES]);
void fmpm_performance_cache_patches(struct fmpm_performance *state, struct fmpm_patch_cache *cache);
uint8_t fmpm_part_velocity(const struct fmpm_preset *preset, uint8_t velocity);
uint8_t fmpm_scaled_breath(uint8_t level, uint8_t depth, uint8_t offset);
uint8_t fmpm_velocity_breath(uint8_t velocity);
bool fmpm_expression_is_breath(const struct fmpm_preset *preset);
enum { FMPM_VOICE_EDIT_PART, FMPM_VOICE_EDIT_MISC, FMPM_VOICE_EDIT_ELEMENT };
struct fmpm_voice_edit {
    uint8_t group, address, value; /* Two-byte depths are packed as signed bytes. */
};
/* Yamaha VL70-m native controller edits for the current voice, device 1. */
bool fmpm_voice_edit_message(const uint8_t *frame, size_t size, struct fmpm_voice_edit *edit);
bool fmpm_performance_voice_edit(struct fmpm_performance *state, struct fmpm_voice_edit edit);
/* Note ownership and effect tails use the same channel-mode dispatch as the voice. */
enum fmpm_channel_action fmpm_channel_mode_action(const struct fmpm_performance *state,
                                                  uint8_t controller, uint8_t value);
struct fmpm_event fmpm_performance_keyboard_note(struct fmpm_performance *state, uint8_t key, uint8_t velocity,
                                                bool velocity_breath);
struct fmpm_event fmpm_performance_discard_notes(struct fmpm_performance *state,
                                                const uint32_t notes[4]);
/* Bank and program only change once the complete record has loaded. */
struct fmpm_event fmpm_performance_select(struct fmpm_performance *state,
                                         unsigned bank, unsigned program,
                                         uint8_t scratch[FMPM_PATCH_GROUP_BYTES]);
/* A validated controller event or a locally generated controller action. */
struct fmpm_event fmpm_performance_control_change(struct fmpm_performance *state, uint8_t index, uint8_t value);
/* Accept one complete channel message. The split API also serves USB MIDI. */
struct fmpm_event fmpm_performance_message(struct fmpm_performance *state,
                                          uint8_t status, uint8_t first, uint8_t second,
                                          uint8_t scratch[FMPM_PATCH_GROUP_BYTES]);
struct fmpm_event fmpm_performance_byte(struct fmpm_performance *state,
                                       struct fmpm_midi_parser *parser, uint8_t byte,
                                       uint8_t scratch[FMPM_PATCH_GROUP_BYTES]);

#endif

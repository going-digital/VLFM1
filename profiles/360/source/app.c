#include "core/synth.h"
#include "core/control_math.h"
#include "core/fixed.h"
#include "btdev.h"

#ifdef PLAT_HOST
#include <stdlib.h>
#include <string.h>
#endif

#include "factory_assets.inc"
#if !FMPM_ROM_ONLY
#if __has_include("internal_assets.inc")
#include "internal_assets.inc"
#else
#define factory_internal NULL
#endif
#endif
#if FMPM_FACTORY_REVERB
#include "core/reverb.h"
#if FMPM_COMPACT_REVERB_RECORDS
#include "core/reverb_record.h"
#endif
#include "reverb_assets.inc"
#endif
struct fmpm_modulation_patch {
    /* Symphonic shares the Chorus-block history and the upper half of its index. */
    uint8_t chorus, phaser, returns[2], to_reverb, variation;
};

#if FMPM_FACTORY_MODULATION
#include "core/chorus.h"
#include "core/phaser.h"
#if FMPM_FACTORY_SYMPHONIC
#include "core/symphonic.h"

struct fmpm_symphonic_patch {
    uint16_t offset;
    uint8_t clock, slow_depth, fast_depth, filter;
};
#endif

struct fmpm_modulation_variation {
    uint8_t row, system, gain[2], returns[2], to_reverb, to_chorus;
#if FMPM_FACTORY_VARIATION_SYMPHONIC
    uint8_t mid_eq;
#endif
};

#include "modulation_assets.inc"
#endif
#if FMPM_FACTORY_EQ
#include "core/insert.h"
#include "eq_assets.inc"
#endif
#if FMPM_FACTORY_SOFTWARE_DRIVE
struct fmpm_drive_patch {
    uint16_t words[FMPM_NATIVE_INSERT_WORDS];
    float dry, wet;
    uint8_t meg_profile;
};

#include "drive_assets.inc"
#endif
#if FMPM_FACTORY_SOFTWARE_AMP
struct fmpm_amp_patch {
    uint16_t words[FMPM_NATIVE_INSERT_WORDS], input[FMPM_AMP_INPUT_WORDS];
    bool system;
    uint8_t meg_profile;
    float dry, wet, return_gain[2], post_insert_send_gain;
};

#include "amp_assets.inc"
#endif
#if FMPM_FACTORY_DELAY || (FMPM_CUSTOM_EFFECTS && (FMPM_FACTORY_SOFTWARE_DRIVE || FMPM_FACTORY_SOFTWARE_AMP))
#include "core/delay_lr.h"
#endif
#if FMPM_FACTORY_DELAY
#if FMPM_FACTORY_STEREO_DELAY
#include "core/delay_stereo.h"

/* Exact Q9 coefficients from the shared software Echo/Cross Delay layout. */
struct fmpm_stereo_delay_patch {
    uint16_t read_offset[4];
    int16_t feedback[2], damping, secondary;
    bool echo;
};
#endif
#if FMPM_FACTORY_EARLY_REF
#include "core/early_ref.h"
#endif
#if FMPM_FACTORY_PITCH_CHANGE
#include "core/pitch_change.h"
#endif
#if FMPM_FACTORY_AURAL_EXCITER
#include "core/aural_exciter.h"
#endif
#if FMPM_FACTORY_COMPRESSOR
#include "core/compressor.h"
#endif
#if FMPM_FACTORY_ROTARY
#include "core/rotary.h"
#endif
#if FMPM_FACTORY_TOUCH_WAH
#include "core/touch_wah.h"
#endif
#if FMPM_FACTORY_TREMOLO
#include "core/tremolo.h"
#endif
#if FMPM_FACTORY_ROOM3
#include "core/room3.h"
#endif

enum fmpm_delay_gain {
    DELAY_DRY, DELAY_WET, DELAY_RETURN, DELAY_TO_REVERB,
#if FMPM_FACTORY_MODULATION
    DELAY_TO_CHORUS,
#endif
    DELAY_GAIN_COUNT
};

struct fmpm_delay_patch {
#if FMPM_FACTORY_DELAY_LCR
    uint16_t words[16];
#else
    uint16_t words[8];
#endif
    uint16_t ages[4];
    bool system;
#if FMPM_FACTORY_DELAY_LCR
    bool center_tap;
#endif
#if FMPM_FACTORY_STEREO_DELAY
    uint8_t stereo;
#endif
#if FMPM_FACTORY_EARLY_REF
    uint8_t early_ref;
#endif
#if FMPM_FACTORY_REFLECTION_RETURN
    bool reflection_return;
#endif
#if FMPM_FACTORY_PITCH_CHANGE
    uint8_t pitch;
#endif
#if FMPM_FACTORY_AURAL_EXCITER
    uint8_t exciter;
#endif
#if FMPM_FACTORY_COMPRESSOR
    uint8_t compressor;
#endif
#if FMPM_FACTORY_ROTARY
    uint8_t rotary;
#endif
#if FMPM_FACTORY_TOUCH_WAH
    uint8_t touch_wah;
#endif
#if FMPM_FACTORY_TREMOLO
    bool tremolo;
#endif
#if FMPM_FACTORY_ROOM3
    bool room3;
#endif
    uint8_t gains[DELAY_GAIN_COUNT][2];
};

#include "delay_assets.inc"
_Static_assert(sizeof(factory_delay_word_slots) == sizeof(factory_delay_patches[0].words) / sizeof(uint16_t),
               "Packed native delay coefficients");
#endif

#if FMPM_FACTORY_REVERB || FMPM_FACTORY_EQ
#include "effect_resolver.inc"
#endif

#include "controller.h"

enum { NO_NOTE = 128, PANEL_VELOCITY = 96, PANEL_BREATH = 96, FIRST_KEY = 53 };
enum { BREATH_CC = 2, EXPRESSION_CC = 11, BREATH_CURVE_LIMIT = 16 };
enum { WX_STEP_FRAMES = FMPM_SAMPLE_RATE / 100, WIND_WX_EXPAND = 2 };
/* These values are also used in the WND1 options byte. */
enum fmpm_breath_input { FMPM_BREATH_CC2 = 0, FMPM_BREATH_CC11 = 1, FMPM_BREATH_YAMAHA = 4 };
enum { WIND_BREATH_MASK = FMPM_BREATH_CC11 | FMPM_BREATH_YAMAHA };
enum { MIDI_BLE_DEVICE = NPORTS, MIDI_INPUTS, ACTIVE_SENSE_MS = 300 };
enum fmpm_page {
    FMPM_HOME, FMPM_WIND, FMPM_PAIR, FMPM_VOICE_EDITOR,
    FMPM_GLOBAL, FMPM_USB, FMPM_DIAGNOSTICS,
#if FMPM_DEMO_PLAYBACK
    FMPM_DEMOS,
#endif
#if FM1B_BT_AUDIO
    FMPM_AUDIO_OUTPUT,
#endif
    FMPM_BREATH_SETUP, FMPM_TOUCH_SETUP, FMPM_MIDI_SETUP, FMPM_MIDI_THRU, FMPM_MODULE, FMPM_TUNING, FMPM_DUMP_OUT, FMPM_INITIALIZE,
};
enum fmpm_save_result { FMPM_SAVE_READY, FMPM_SAVE_OK, FMPM_SAVE_FAILED };
enum fmpm_initialize { FMPM_INIT_NONE, FMPM_INIT_SYSTEM, FMPM_INIT_FACTORY };

enum fmpm_voice_editor_phase {
    VOICE_EDITOR_CLOSED, VOICE_EDITOR_DESTINATION, VOICE_EDITOR_FIELDS,
    VOICE_EDITOR_LOADING, VOICE_EDITOR_SAVING, VOICE_EDITOR_RECALLING,
    VOICE_EDITOR_DISCARDING, VOICE_EDITOR_MENU, VOICE_EDITOR_EXIT, VOICE_EDITOR_VALIDATING,
};

static struct fmpm_voice_editor {
    volatile uint8_t phase;
    uint8_t source_bank, source_program, dest_bank, slot, group, return_phase;
    uint16_t field;
    uint8_t curve, curve_point, curve_lane, key, name_position, effect_profile;
    uint8_t save_result;
    uint16_t confirmed_revision;
    bool copy, replace_confirmed, import_busy, changed, previewed, preview_failed;
    bool menu_entry, exit_after_save, discard_selected, preview_pending;
    char name[9];
    struct fmpm_voice_overrides overrides;
} fmpm_editor;

static bool fmpm_editor_owns_slot(unsigned slot)
{
    return fmpm_editor.dest_bank == FMPM_CUSTOM_BANK && slot == fmpm_editor.slot && fmpm_editor.phase >= VOICE_EDITOR_FIELDS;
}

static void fmpm_editor_audio(void);

/* WND1–WND3. The flash object's CRC and replacement are handled by the platform. */
#define WIND_SETUP_V1 UINT32_C(0x31444e57)
#define WIND_SETUP_V2 UINT32_C(0x32444e57)
#define WIND_SETUP_V3 UINT32_C(0x33444e57)
enum { WIND_SETUP_V2_BYTES = 24 };
struct fmpm_wind_setup {
    uint32_t magic;
    uint8_t channel, octave, breath_curve, options;
};
_Static_assert(sizeof(struct fmpm_wind_setup) == 8, "Legacy Wind setup format");

struct fmpm_saved_controller {
    struct fmpm_wind_setup wind;
    struct fmpm_controller_setup controller;
};
_Static_assert(sizeof(struct fmpm_saved_controller) == 32 &&
               offsetof(struct fmpm_saved_controller, controller.master_tuning) == 22,
               "Controller setup format");
static volatile uint8_t fmpm_sysex_device = FMPM_MIDI_ALL;

struct fmpm_wind_value {
    uint16_t raw[MIDI_INPUTS];
    uint8_t priority[MIDI_INPUTS];
};

static const struct {
    uint8_t cc, initial;
    bool reset_by_cc121;
} fmpm_voice_controls[] = {
    {1, 0, true}, {4, 127, true}, {13, 64, true}, {16, 0, false},
};
enum { VOICE_CONTROL_COUNT = sizeof(fmpm_voice_controls) / sizeof(fmpm_voice_controls[0]) };

enum { WIND_BREATH_UNSHAPED = 128, WIND_BEND_UNSET = 16384 };

struct fmpm_panel_requests {
    int bank_step, program_step;
    unsigned channel;
    int octave, breath_curve;
    uint8_t breath_input;
    bool wx_expand, factory_recall;
#if FMPM_DEMO_PLAYBACK
    uint8_t demo_action; /* 0 unchanged, 1 stop, 2 and up song number plus two */
#endif
    struct fmpm_controller_setup controller;
};

struct fmpm_panel_view {
    char name[9];
    uint8_t bank, program, channel, breath, note, port;
    bool failed, midi_seen;
    uint32_t midi_at;
#if FMPM_DEMO_PLAYBACK
    bool demo_playing;
#endif
};

static PLAT_POOL struct fmpm_synth fmpm_voice;
enum { FMPM_BANK_STEPS = 60 };
static PLAT_POOL struct fmpm_patch_cache fmpm_patch_scratch;
static struct fmpm_custom_bulk_reader fmpm_custom_reader;
static struct fmpm_custom_voice fmpm_custom_pending[FMPM_CUSTOM_SLOTS];
_Static_assert(OBJ_INTERNAL_FIRST - OBJ_CUSTOM_FIRST == FMPM_CUSTOM_SLOTS, "Custom slot storage map");
#ifdef PLAT_HOST
static uint8_t fmpm_custom_records[FMPM_CUSTOM_SLOTS][FMPM_CUSTOM_EDIT_BYTES];
#endif
static const uint8_t *fmpm_custom_slots[FMPM_CUSTOM_SLOTS];
static uint16_t fmpm_custom_revision[FMPM_CUSTOM_SLOTS];
static uint8_t fmpm_custom_extended, fmpm_custom_model_options;
static volatile uint8_t fmpm_custom_ready;
static struct fmpm_synth_assets fmpm_assets;
#if FMPM_FACTORY_MODULATION
#if defined(PLAT_HOST) || !FMPM_DEMO_PLAYBACK || !FMPM_FACTORY_DELAY
static float fmpm_chorus_history[FACTORY_CHORUS_HISTORY];
#endif
#if !FMPM_FACTORY_DELAY
static PLAT_POOL float fmpm_variation_history[FACTORY_VARIATION_HISTORY];
#endif
static union {
    struct fmpm_chorus chorus;
    struct fmpm_phaser phaser;
#if FMPM_FACTORY_SYMPHONIC
    struct fmpm_symphonic symphonic;
#endif
} fmpm_chorus_block;
#if FMPM_FACTORY_SYMPHONIC
static struct fmpm_symphonic_config fmpm_symphonic_config;
#endif
static union {
    struct fmpm_chorus chorus;
#if FMPM_FACTORY_VARIATION_SYMPHONIC
    struct fmpm_symphonic symphonic;
#endif
} fmpm_variation;
#if FMPM_FACTORY_VARIATION_SYMPHONIC
static struct fmpm_symphonic_config fmpm_variation_symphonic_config;
static float fmpm_variation_mid_state[2];
#endif
static bool fmpm_modulation_dirty;
static const struct fmpm_modulation_patch *fmpm_modulation_patch;
static const struct fmpm_modulation_variation *fmpm_variation_patch;
static bool fmpm_modulation_fed;
#endif
#if FMPM_FACTORY_REVERB
static PLAT_POOL struct fmpm_reverb fmpm_reverb;
static bool fmpm_reverb_dirty;
static bool fmpm_reverb_active;
static volatile bool fmpm_test_bypass_output_effects;
#endif
#if FMPM_FACTORY_DELAY
enum {
#if FMPM_FACTORY_STEREO_DELAY
    EFFECT_POOL_SAMPLES = FACTORY_EFFECT_HISTORY_SAMPLES,
#else
    EFFECT_POOL_LIMIT = FMPM_REVERB_SAMPLES + 10240,
    EFFECT_POOL_SAMPLES = FACTORY_EFFECT_HISTORY_SAMPLES < EFFECT_POOL_LIMIT ?
                          FACTORY_EFFECT_HISTORY_SAMPLES : EFFECT_POOL_LIMIT,
#endif
    EFFECT_TAIL_SAMPLES = FACTORY_EFFECT_HISTORY_SAMPLES - EFFECT_POOL_SAMPLES,
};
#if !defined(PLAT_HOST) && FMPM_DEMO_PLAYBACK
/* The speaker-only diagnostic borrows the output-effects delay lines
 * while they are bypassed. The standard renderer keeps its sample layout. */
enum { DRY_PCM_CAPACITY = EFFECT_POOL_SAMPLES
#if FMPM_FACTORY_MODULATION
    + FACTORY_CHORUS_HISTORY
#endif
};
static PLAT_POOL union {
    struct {
        float effects[EFFECT_POOL_SAMPLES];
#if FMPM_FACTORY_MODULATION
        float chorus[FACTORY_CHORUS_HISTORY];
#endif
    } wet;
    uint32_t dry_pcm[DRY_PCM_CAPACITY];
} fmpm_output_memory;
/* Test-only PCM lease at the end of the packed effects pool. Check every
 * reverb and Variation reset against the lease before it processes audio. */
enum { DEMO_WET_HISTORY_WORDS = 46500, JAZZ_DEMO_HISTORY_WORDS = 40344 };
static unsigned fmpm_demo_wet_history;
static bool fmpm_demo_wet_lease, fmpm_demo_wet_conflict, fmpm_demo_meter_defer;
_Static_assert(EFFECT_POOL_SAMPLES > DEMO_WET_HISTORY_WORDS, "Demo wet queue needs an effects tail");
#define DEMO_EFFECT_CAPACITY (fmpm_demo_wet_lease ? fmpm_demo_wet_history : EFFECT_POOL_SAMPLES)
#define fmpm_effect_history fmpm_output_memory.wet.effects
#if FMPM_FACTORY_MODULATION
#define fmpm_chorus_history fmpm_output_memory.wet.chorus
#endif
#else
#define DEMO_EFFECT_CAPACITY EFFECT_POOL_SAMPLES
static PLAT_POOL float fmpm_effect_history[EFFECT_POOL_SAMPLES];
#endif
static float fmpm_delay_tail[EFFECT_TAIL_SAMPLES ? EFFECT_TAIL_SAMPLES : 1];
static unsigned fmpm_reverb_history_samples;
/* The Variation block runs one algorithm at a time. Each route resets
 * its member before publishing fmpm_delay_patch to the mixer. */
static union {
    struct fmpm_delay_lr delay;
#if FMPM_FACTORY_STEREO_DELAY
    struct fmpm_delay_stereo stereo_delay;
#endif
#if FMPM_FACTORY_EARLY_REF
    struct fmpm_early_ref early_ref;
#endif
#if FMPM_FACTORY_PITCH_CHANGE
    struct fmpm_pitch_change pitch_change;
#endif
#if FMPM_FACTORY_AURAL_EXCITER
    struct fmpm_exciter exciter;
#endif
#if FMPM_FACTORY_COMPRESSOR
    struct fmpm_compressor compressor;
#endif
#if FMPM_FACTORY_TOUCH_WAH
    struct fmpm_touch_wah touch_wah;
#endif
#if FMPM_FACTORY_ROTARY
    struct fmpm_rotary rotary;
#endif
#if FMPM_FACTORY_TREMOLO
    struct fmpm_tremolo tremolo;
#endif
#if FMPM_FACTORY_ROOM3
    struct fmpm_room3 room3;
#endif
} fmpm_variation_state;
#if FMPM_FACTORY_STEREO_DELAY
static struct fmpm_delay_stereo_config fmpm_stereo_config;
#endif
static const struct fmpm_delay_patch *fmpm_delay_patch;
#if FMPM_FACTORY_COMPRESSOR
static const struct fmpm_compressor_config *fmpm_compressor_config;
#if FMPM_CUSTOM_EFFECTS
static struct fmpm_compressor_config fmpm_edited_compressor;
#endif
#endif
#if FMPM_FACTORY_AURAL_EXCITER
static const struct fmpm_exciter_config *fmpm_exciter_config;
#if FMPM_CUSTOM_EFFECTS
static struct fmpm_exciter_config fmpm_edited_exciter;
#endif
#endif
#if FMPM_FACTORY_TREMOLO
static const struct fmpm_tremolo_config *fmpm_tremolo_config;
#if FMPM_CUSTOM_EFFECTS
static struct fmpm_tremolo_config fmpm_edited_tremolo;
#endif
#endif
static float fmpm_delay_gains[DELAY_GAIN_COUNT][2];
static bool fmpm_delay_dirty;
#endif
#if FMPM_FACTORY_EQ
static struct fmpm_insert_eq fmpm_eq;
static struct fmpm_insert_eq fmpm_custom_variation_eq;
#if FMPM_CUSTOM_EFFECTS
static struct fmpm_insert_eq fmpm_stereo_eq[2];
static bool fmpm_stereo_eq_active;
#endif
static bool fmpm_eq_dirty;
static bool fmpm_eq_active, fmpm_custom_variation_eq_active;
#endif
#if FMPM_FACTORY_SOFTWARE_DRIVE
static struct fmpm_insert_drive fmpm_drive;
static bool fmpm_drive_active;
#endif
#if FMPM_FACTORY_SOFTWARE_AMP
static struct fmpm_amp fmpm_amp;
static const struct fmpm_amp_patch *fmpm_amp_patch;
#endif

/* The audio callback owns the engine. Main publishes panel requests under
 * plat_lock and reads a separate display snapshot the same way. */
static volatile struct fmpm_panel_requests fmpm_requests;
static volatile struct fmpm_panel_view fmpm_display;
static volatile bool fmpm_muted, fmpm_panic_pending;
#if FMPM_DEMO_PLAYBACK
#if !FMPM_ROM_ONLY
struct fmpm_demo_song {
    const char *name;
    const uint8_t *score, *voice;
    uint16_t events;
};

#include "demo_assets.inc"
#endif

enum { DEMO_COUNT = sizeof(demo_songs) / sizeof(demo_songs[0]), DEMO_TAIL_TICKS = 125 };
/* Score ticks are 1/96 second. At 44.1 kHz they are 3675 eighth-samples. */
_Static_assert(FMPM_SAMPLE_RATE == 44100, "Demo score clock");
enum { DEMO_TICK_UNITS = 3675, DEMO_FRAME_UNITS = 8 };
static struct {
    const uint8_t *cursor;
    uint32_t elapsed, due;
    uint16_t remaining;
    uint8_t bank, program;
} fmpm_demo;
static const uint8_t *fmpm_demo_voices[FMPM_CUSTOM_SLOTS];

/* A missed DMA half still consumes hardware sample time. Keep the score
 * clock advancing, even when no new tone block can be rendered for it. */
static inline void fmpm_demo_skip_output(unsigned frames)
{
    if (fmpm_demo.cursor)
        fmpm_demo.elapsed += frames * DEMO_FRAME_UNITS;
}
#endif
static struct {
    uint32_t keys, playing_keys;
#ifdef APP_TOUCH
    uint32_t analog_keys, sensed_keys;
    uint8_t sensed_velocity[NKEYS];
#endif
    struct { uint32_t last_ms; bool armed; } active_sense[MIDI_INPUTS];
    struct fmpm_wind_value breath_history, bend_history, hold_history;
    struct fmpm_wind_value expression_history, pressure_history;
    struct fmpm_wind_value voice_control_history[VOICE_CONTROL_COUNT];
    uint8_t note_inputs[128], sounding_inputs, last_wind_input, controller_input, ble_connected;
    struct fmpm_controller_setup controller;
    struct fmpm_touch_eg touch;
    uint8_t channel;
    bool xg_silent;
    uint8_t wind_breath, default_breath;
    uint8_t raw_bend_lsb, raw_bend_msb, wx_position, wx_target;
    unsigned wx_frames;
    int octave, breath_curve;
    float gain;
    bool failed, audition_breath, wind_breath_unshaped, wx_expand;
    uint8_t breath_input, midi_port;
    bool midi_seen;
    uint32_t midi_at;
} fmpm_audio;
static struct {
    uint32_t buttons;
    int octave, breath_curve;
    unsigned channel;
    enum fmpm_page page;
    uint8_t global_item, wind_field;
    uint8_t initialize_confirm, initialize_pending;
    struct fmpm_controller_setup controller;
#if FMPM_DEMO_PLAYBACK
    uint8_t demo_index;
#endif
    bool redraw, usb_toggle, wx_expand, save_pending, internal_save;
    uint8_t breath_input;
    enum fmpm_save_result save_result;
    enum fmpm_save_result custom_result;
    struct fmpm_panel_view previous;
    bool previous_activity;
    uint32_t meter_at, audio_stats_at, audio_cpu, audio_xruns;
    int devices, pair_event, usb_state;
} fmpm_ui;

#if FM1B_BT_AUDIO
enum fmpm_bt_action { BT_SCAN, BT_CONNECT, BT_RECONNECT, BT_DISCONNECT, BT_TOGGLE_OUTPUT };
static struct {
    unsigned actions;
    int device, state;
    uint8_t field;
    char name[17];
} fmpm_bt;

/* Scanning and connection requests run in app_frame, outside the input-only
 * pass the platform uses while the audio queue is busy. */
static void fmpm_bt_update(void)
{
    unsigned actions = fmpm_bt.actions;
    fmpm_bt.actions = 0;
    if (actions & (1u << BT_DISCONNECT)) {
        plat_bta_on(0);
    } else {
        if (actions & (1u << BT_SCAN)) {
            plat_bta_on(1);
            plat_bta_scan(1);
        }
        if (actions & (1u << BT_RECONNECT)) {
            plat_bta_on(1);
            (void)plat_bta_reconnect(0);
        }
        if (actions & (1u << BT_CONNECT))
            plat_bta_pick(fmpm_bt.device);
        if (actions & (1u << BT_TOGGLE_OUTPUT))
            plat_bta_output(!plat_bta_out_device());
    }
    if (fmpm_ui.page != FMPM_AUDIO_OUTPUT)
        return;
    int state = plat_bta_state();
    char name[17] = "";
    bool linked = state >= PLAT_BTA_PAGING && state <= PLAT_BTA_STREAMING;
    if (linked)
        plat_bta_known(0, name);
    else if (!plat_bta_found(fmpm_bt.device, name)) {
        fmpm_bt.device = 0;
        plat_bta_found(0, name);
    }
    if (actions || state != fmpm_bt.state || memcmp(name, fmpm_bt.name, sizeof(name)) != 0)
        fmpm_ui.redraw = true;
    fmpm_bt.state = state;
    memcpy(fmpm_bt.name, name, sizeof(name));
}
#endif

/* Only a complete pair may be published to the main loop. A ready slot's
 * staging bytes stay immutable during its flash write. */
static PLAT_POOL struct fmpm_preset fmpm_current_draft;
static volatile uint16_t fmpm_current_received;
static volatile bool fmpm_current_exporting;
static uint32_t fmpm_current_at;
static uint8_t fmpm_current_device;
enum { FMPM_CURRENT_COMPLETE = (1u << FMPM_CURRENT_BLOCKS) - 1 };

void app_custom_usb_reset(void)
{
    fmpm_current_received = 0;
    fmpm_custom_reader.receiving = false;
    for (unsigned slot = 0; slot < FMPM_CUSTOM_SLOTS; ++slot)
        if (!(fmpm_custom_ready & (1u << slot)))
            fmpm_custom_pending[slot].received = 0;
}

#include "controller.inc"

static void fmpm_internal_enqueue(const struct fmpm_custom_block *block);

void app_sysex_byte(uint8_t byte)
{
    if (fmpm_sysex_device == FMPM_MIDI_OFF)
        return;
    struct fmpm_custom_block block;
    int result = fmpm_custom_bulk_feed(&fmpm_custom_reader, byte, &block);
    if (result < 0) {
        app_custom_usb_reset();
        if (byte == 0xf0)
            fmpm_custom_reader.receiving = true;
        return;
    }
    if (result == 0 || !fmpm_sysex_allowed(block.device))
        return;
    if (!block.request && block.address != FMPM_NATIVE_SYSTEM && block.address < FMPM_NATIVE_CUSTOM_COMMON) {
        int index = fmpm_current_block_index(block.model, block.address, block.mid, block.slot);
        if (index < 0 || fmpm_current_exporting || fmpm_current_received == FMPM_CURRENT_COMPLETE)
            return;
        uint32_t now = plat_ms();
        if (index == 0) {
            fmpm_current_received = 0;
            fmpm_current_device = block.device;
        } else if (!fmpm_current_received || block.device != fmpm_current_device || now - fmpm_current_at > 1500) {
            return;
        }
        const struct fmpm_current_block *section = &fmpm_current_blocks[index];
        uint8_t *draft = (uint8_t *)&fmpm_current_draft + section->offset;
        unsigned bit = 1u << index;
        if ((fmpm_current_received & bit) && memcmp(draft, block.payload, section->bytes)) {
            fmpm_current_received = 0;
            return;
        }
        memcpy(draft, block.payload, section->bytes);
        fmpm_current_at = now;
        fmpm_current_received |= (uint16_t)bit;
        return;
    }
    if (block.request || block.address == FMPM_INTERNAL_NATIVE_ADDRESS || block.address == FMPM_NATIVE_SYSTEM) {
        fmpm_internal_enqueue(&block);
        return;
    }
    uint8_t mask = (uint8_t)(1u << block.slot);
    if ((fmpm_custom_ready & mask) || fmpm_editor_owns_slot(block.slot))
        return;
    struct fmpm_custom_voice *pending = &fmpm_custom_pending[block.slot];
    result = fmpm_custom_voice_add(pending, &block);
    if (result < 0)
        pending->received = 0;
    else if (result > 0)
        fmpm_custom_ready |= mask;
}

static bool fmpm_valid_custom(const uint8_t *record)
{
    const uint8_t *element = record + FMPM_PATCH_BYTES - FMPM_ELEMENT_BYTES;
    return element[0x2a0] < 4 && element[0x42] <= element[0x43] && element[0x43] < 128;
}

static const uint8_t *fmpm_load_custom_slot(unsigned slot, bool *extended, bool *has_model_options)
{
    unsigned object = OBJ_CUSTOM_FIRST + slot;
    unsigned length = plat_store_size(object);
    *extended = length == FMPM_CUSTOM_EDIT_BYTES || length == FMPM_CUSTOM_LEGACY_EDIT_BYTES;
    *has_model_options = false;
    if (!*extended && length != FMPM_PATCH_BYTES)
        return NULL;
#ifdef PLAT_HOST
    uint8_t *data = fmpm_custom_records[slot];
    const uint8_t *record = plat_store_load(object, data, length) == (int)length ? data : NULL;
#else
    const uint8_t *record = app_custom_store_view(object, length);
#endif
    if (!record || !fmpm_valid_custom(record))
        return NULL;
    *has_model_options = length == FMPM_CUSTOM_EDIT_BYTES;
    return record;
}

#include "internal_store.inc"
#include "internal_midi.inc"

#if FMPM_ROM_ONLY && !defined(PLAT_HOST)
/* USB librarian reads run on the main loop. Keep their snapshot separate
 * from the audio core's decompression cache and the editable Custom slots. */
static bool fmpm_voice_dump(const uint8_t *p, uint32_t n)
{
    if (n != 8 || p[0] != 0x7d || p[1] != 0x56 || p[2] != 0x4c || p[3] != 1)
        return false;
    static PLAT_POOL uint8_t snapshot[FMPM_CUSTOM_EDIT_BYTES];
    static unsigned length, bank, program;
    unsigned offset = (unsigned)p[6] * 128u + p[7];
    unsigned status = 0;
    if (!offset) {
        bank = p[4];
        program = p[5];
        length = 0;
        if (bank == FMPM_CUSTOM_BANK && program < FMPM_CUSTOM_SLOTS) {
            unsigned size = plat_store_size(OBJ_CUSTOM_FIRST + program);
            if (fmpm_custom_slots[program] && size >= FMPM_PATCH_BYTES && size <= sizeof snapshot) {
                memcpy(snapshot, fmpm_custom_slots[program], size);
                length = size;
            } else if (factory_internal && fmpm_patch_read(factory_bank, sizeof(factory_bank), 0,
                                                          fmpm_factory_custom_program(program), snapshot)) {
                length = FMPM_PATCH_BYTES;
            }
        } else if (bank == FMPM_INTERNAL_BANK && program < FMPM_INTERNAL_SLOTS) {
            struct fmpm_internal_voice factory;
            const struct fmpm_internal_voice *voice =
                fmpm_performance_internal(&fmpm_voice.performance, program, &factory);
            unsigned model_bank = voice ? voice->bank : 1;
            unsigned model_program = voice ? voice->program : program;
            if (model_bank == FMPM_CUSTOM_BANK && fmpm_custom_slots[model_program]) {
                memcpy(snapshot, fmpm_custom_slots[model_program], FMPM_PATCH_BYTES);
                length = FMPM_PATCH_BYTES;
            } else {
                if (model_bank == FMPM_CUSTOM_BANK && factory_internal) {
                    model_bank = 0;
                    model_program = fmpm_factory_custom_program(model_program);
                }
                if (fmpm_patch_read(factory_bank, sizeof(factory_bank), model_bank, model_program, snapshot))
                    length = FMPM_PATCH_BYTES;
            }
            if (length && voice) {
                if (voice->version == FMPM_INTERNAL_NATIVE_VERSION) {
                    fmpm_internal_materialize(&factory, voice, snapshot, &factory_tables.typed.presets);
                    voice = &factory;
                }
                memcpy(snapshot, voice->common, FMPM_PATCH_COMMON_BYTES);
                memcpy(snapshot + FMPM_PATCH_COMMON_BYTES, voice->controls, FMPM_INTERNAL_CONTROLS);
                memcpy(snapshot + FMPM_PATCH_BYTES, &voice->overrides, sizeof(voice->overrides));
                length = FMPM_CUSTOM_EDIT_BYTES;
            }
        } else if (bank == 0 || bank == 1 || bank == FMPM_WINDLIST_BANK) {
            _Static_assert(FMPM_PATCH_GROUP_BYTES <= sizeof snapshot, "One preset per ROM-only stream");
            if (fmpm_patch_read(factory_bank, sizeof(factory_bank), bank, program, snapshot))
                length = FMPM_PATCH_BYTES;
        }
    }
    if (bank != p[4] || program != p[5] || (length && offset >= length))
        status = 2;
    else if (!length)
        status = 1;
    unsigned count = status ? 0 : length - offset;
    if (count > 49)
        count = 49;
    uint8_t reply[72] = {0xf0, 0x7d, 0x56, 0x4c, 2, p[4], p[5], p[6], p[7],
                         status, length >> 7, length & 127u, count};
    unsigned write = 13;
    for (unsigned i = 0; i < count;) {
        unsigned mask_slot = write++;
        unsigned mask = 0;
        for (unsigned bit = 0; bit < 7 && i < count; ++bit, ++i) {
            unsigned value = snapshot[offset + i];
            mask |= (value >> 7) << bit;
            reply[write++] = value & 127u;
        }
        reply[mask_slot] = mask;
    }
    unsigned checksum = 0;
    for (unsigned i = 4; i < write; ++i)
        checksum += reply[i];
    reply[write++] = (uint8_t)(-checksum & 127u);
    reply[write++] = 0xf7;
    ota_wire_send(reply, write);
    return true;
}
#endif

static void fmpm_save_custom_voice(void)
{
    if (fmpm_editor.dest_bank == FMPM_INTERNAL_BANK && fmpm_editor.phase == VOICE_EDITOR_SAVING) {
        fmpm_save_internal();
        return;
    }
    for (unsigned slot = 0; slot < FMPM_CUSTOM_SLOTS; ++slot) {
        uint8_t mask = (uint8_t)(1u << slot);
        if (!(fmpm_custom_ready & mask))
            continue;
        struct fmpm_custom_voice *pending = &fmpm_custom_pending[slot];
        bool editor_save = fmpm_editor_owns_slot(slot) && fmpm_editor.phase == VOICE_EDITOR_SAVING;
        unsigned length = FMPM_PATCH_BYTES;
        if (editor_save) {
            struct fmpm_voice_overrides defaults;
            fmpm_voice_overrides_default(&defaults, &factory_tables.typed.presets);
            if (memcmp(&defaults, &fmpm_editor.overrides, sizeof(defaults))) {
                memcpy(pending->record + FMPM_PATCH_BYTES, &fmpm_editor.overrides, sizeof(defaults));
                length = fmpm_editor.overrides.model_options ? FMPM_CUSTOM_EDIT_BYTES : FMPM_CUSTOM_LEGACY_EDIT_BYTES;
            }
        }
        bool saved = fmpm_valid_custom(pending->record) &&
                     plat_store_save(OBJ_CUSTOM_FIRST + slot, pending->record, length) == 0;
        bool extended, has_model_options;
        const uint8_t *record = saved ? fmpm_load_custom_slot(slot, &extended, &has_model_options) : NULL;
        uint32_t lock = plat_lock();
        if (record) {
            fmpm_custom_slots[slot] = record;
            fmpm_custom_extended = (fmpm_custom_extended & ~mask) | (extended ? mask : 0);
            fmpm_custom_model_options = (fmpm_custom_model_options & ~mask) | (has_model_options ? mask : 0);
            if (fmpm_voice.performance.custom_voices == fmpm_custom_slots) {
                fmpm_voice.performance.custom_edit_mask = fmpm_custom_extended;
                fmpm_voice.performance.custom_model_options_mask = fmpm_custom_model_options;
            }
            ++fmpm_custom_revision[slot];
        }
        pending->received = 0;
        fmpm_custom_ready &= (uint8_t)~mask;
        if (editor_save) {
            if (record) {
                fmpm_editor.changed = false;
                fmpm_editor.preview_pending = false;
            }
            fmpm_editor.save_result = record ? FMPM_SAVE_OK : FMPM_SAVE_FAILED;
            fmpm_editor.phase = record ? VOICE_EDITOR_RECALLING :
                fmpm_editor.copy ? VOICE_EDITOR_DESTINATION : fmpm_editor.return_phase;
            if (!record)
                fmpm_editor.exit_after_save = false;
        }
        plat_unlock(lock);
        fmpm_ui.internal_save = false;
        fmpm_ui.custom_result = record ? FMPM_SAVE_OK : FMPM_SAVE_FAILED;
        fmpm_ui.redraw = true;
        break;
    }
}

static void fmpm_publish(void)
{
    const struct fmpm_performance *perf = &fmpm_voice.performance;
    struct fmpm_panel_view view = {
        .bank = perf->bank, .program = perf->program,
        .channel = fmpm_audio.channel, .breath = perf->sources[BREATH_CC], .note = perf->active_note,
        .failed = fmpm_audio.failed, .port = fmpm_audio.midi_port,
        .midi_seen = fmpm_audio.midi_seen, .midi_at = fmpm_audio.midi_at,
#if FMPM_DEMO_PLAYBACK
        .demo_playing = fmpm_demo.cursor != NULL,
#endif
    };
    memcpy(view.name, fmpm_audio.xg_silent ? (const uint8_t *)"Silence " : perf->preset.header, 8);
    for (unsigned i = 8; i > 0 && view.name[i - 1] == ' '; --i)
        view.name[i - 1] = '\0';
    fmpm_display = view;
}

static void fmpm_load_wind_setup(void)
{
    struct fmpm_saved_controller saved;
    fmpm_ui.controller = fmpm_controller_defaults;
    int size = plat_store_size(OBJ_WIND_SETUP);
    if ((size != sizeof(saved.wind) && size != WIND_SETUP_V2_BYTES && size != sizeof(saved)) ||
        plat_store_load(OBJ_WIND_SETUP, &saved, size) != size)
        return;
    const struct fmpm_wind_setup *wind = &saved.wind;
    bool legacy = size == sizeof(saved.wind);
    uint32_t magic = legacy ? WIND_SETUP_V1 : size == WIND_SETUP_V2_BYTES ? WIND_SETUP_V2 : WIND_SETUP_V3;
    if (wind->magic != magic ||
        wind->channel > (legacy ? 15 : FMPM_MIDI_OFF) || wind->octave > 4 ||
        wind->breath_curve > 2 * BREATH_CURVE_LIMIT || wind->options > (WIND_BREATH_MASK | WIND_WX_EXPAND) ||
        (wind->options & WIND_BREATH_MASK) == WIND_BREATH_MASK)
        return;
    fmpm_ui.channel = wind->channel;
    fmpm_ui.octave = (int)wind->octave - 2;
    fmpm_ui.breath_curve = (int)wind->breath_curve - BREATH_CURVE_LIMIT;
    fmpm_ui.breath_input = wind->options & WIND_BREATH_MASK;
    fmpm_ui.wx_expand = (wind->options & WIND_WX_EXPAND) != 0;
    const struct fmpm_controller_setup *ctl = &saved.controller;
    if (!legacy && ctl->mode <= FMPM_BREATH_TOUCH && ctl->device <= FMPM_MIDI_ALL &&
        ctl->breath_lock <= 1 && ctl->lip_lock <= 1 && ctl->receive_sysex <= 1 &&
        ctl->thru <= FMPM_THRU_BLE && ctl->note_filter <= FMPM_MIDI_ALL &&
        (ctl->velocity_depth | ctl->velocity_offset | ctl->touch_time | ctl->low_depth |
         ctl->low_offset | ctl->high_depth | ctl->high_offset) <= 127)
        memcpy(&fmpm_ui.controller, ctl, offsetof(struct fmpm_controller_setup, master_tuning));
    if (magic == WIND_SETUP_V3 && ctl->master_tuning >= -1024 && ctl->master_tuning <= 1023 &&
        ctl->system_transpose >= -24 && ctl->system_transpose <= 24 && ctl->master_volume <= 127 &&
        ctl->dump_interval <= 4 && ctl->transmit_channel < FMPM_MIDI_ALL) {
        fmpm_ui.controller.master_tuning = ctl->master_tuning;
        fmpm_ui.controller.system_transpose = ctl->system_transpose;
        fmpm_ui.controller.master_volume = ctl->master_volume;
        fmpm_ui.controller.dump_interval = ctl->dump_interval;
        fmpm_ui.controller.transmit_channel = ctl->transmit_channel;
        if (ctl->xg_mode <= 1 && ctl->xg_part <= FMPM_MIDI_ALL && ctl->xg_channel <= FMPM_MIDI_OFF) {
            fmpm_ui.controller.xg_mode = ctl->xg_mode;
            fmpm_ui.controller.xg_part = ctl->xg_part;
            fmpm_ui.controller.xg_channel = ctl->xg_channel;
        }
    }
    if (legacy)
        fmpm_ui.controller.breath_lock = fmpm_ui.controller.lip_lock = 1;
}

static void fmpm_save_wind_setup(void)
{
    uint32_t lock = plat_lock();
    const struct fmpm_saved_controller setup = {
        .wind = {
            .magic = WIND_SETUP_V3, .channel = (uint8_t)fmpm_ui.channel,
            .octave = (uint8_t)(fmpm_ui.octave + 2),
            .breath_curve = (uint8_t)(fmpm_ui.breath_curve + BREATH_CURVE_LIMIT),
            .options = fmpm_ui.breath_input | (fmpm_ui.wx_expand ? WIND_WX_EXPAND : 0),
        },
        .controller = fmpm_ui.controller,
    };
    plat_unlock(lock);
    bool saved = plat_store_save(OBJ_WIND_SETUP, &setup, sizeof(setup)) == 0;
    if (saved) {
        fmpm_ui.save_result = FMPM_SAVE_OK;
        app_say("Setup saved", "");
    } else {
        fmpm_ui.save_result = FMPM_SAVE_FAILED;
        app_say("Save failed", "");
    }
    fmpm_ui.redraw = true;
}

static bool fmpm_reset_voice_store(void)
{
    /* Each object is independently committed. A failed write leaves that
     * object and the remaining ones intact and a retry skips completed work. */
    static const uint8_t tombstone;
    for (unsigned i = 0; i < FMPM_CUSTOM_SLOTS + FMPM_INTERNAL_GROUPS; ++i) {
        bool custom = i < FMPM_CUSTOM_SLOTS;
        unsigned slot = custom ? i : i - FMPM_CUSTOM_SLOTS;
        unsigned object = (custom ? OBJ_CUSTOM_FIRST : OBJ_INTERNAL_FIRST) + slot;
        if (plat_store_size(object) <= 0)
            continue;
        if (plat_store_save(object, &tombstone, 0) != 0)
            return false;
        uint32_t lock = plat_lock();
        if (custom) {
            fmpm_custom_slots[slot] = NULL;
            fmpm_custom_extended &= (uint8_t)~(1u << slot);
            fmpm_custom_model_options &= (uint8_t)~(1u << slot);
            if (fmpm_voice.performance.custom_voices == fmpm_custom_slots) {
                fmpm_voice.performance.custom_edit_mask = fmpm_custom_extended;
                fmpm_voice.performance.custom_model_options_mask = fmpm_custom_model_options;
            }
            ++fmpm_custom_revision[slot];
        } else {
            fmpm_internal_groups[slot] = NULL;
        }
        plat_unlock(lock);
    }
    return true;
}

static void fmpm_initialize_setup(unsigned action)
{
    if (fmpm_panel_dump.scope) {
        fmpm_ui.save_result = FMPM_SAVE_FAILED;
        return;
    }
    bool factory = action == FMPM_INIT_FACTORY;
    if (factory) {
        uint32_t lock = plat_lock();
        fmpm_sysex_device = FMPM_MIDI_OFF;
        bool available = fmpm_custom_ready == 0 && fmpm_internal_head == fmpm_internal_tail;
        plat_unlock(lock);
        bool saved = available && fmpm_reset_voice_store();
        fmpm_publish_sysex_setup(&fmpm_ui.controller);
        if (!saved) {
            fmpm_ui.save_result = FMPM_SAVE_FAILED;
            fmpm_ui.redraw = true;
            return;
        }
    }
    static const uint8_t tombstone;
    if (plat_store_size(OBJ_WIND_SETUP) > 0 && plat_store_save(OBJ_WIND_SETUP, &tombstone, 0) != 0) {
        fmpm_ui.save_result = FMPM_SAVE_FAILED;
        fmpm_ui.redraw = true;
        return;
    }
    uint32_t lock = plat_lock();
    fmpm_ui.channel = fmpm_requests.channel = 0;
    fmpm_ui.breath_curve = fmpm_requests.breath_curve = 0;
    fmpm_ui.breath_input = fmpm_requests.breath_input = FMPM_BREATH_CC2;
    fmpm_ui.octave = fmpm_requests.octave = 0;
    fmpm_ui.wx_expand = fmpm_requests.wx_expand = false;
    fmpm_ui.controller = fmpm_requests.controller = fmpm_controller_defaults;
    fmpm_publish_sysex_setup(&fmpm_ui.controller);
    app_custom_usb_reset();
    fmpm_requests.factory_recall = factory;
    fmpm_ui.save_result = FMPM_SAVE_OK;
    fmpm_ui.redraw = true;
    plat_unlock(lock);
}

static unsigned fmpm_midi_channel(unsigned voice, const struct fmpm_controller_setup *ctl);

void app_init(void)
{
#if defined(PLAT_HOST) && FMPM_FACTORY_REVERB
    fmpm_test_bypass_output_effects = getenv("FMPM_HOST_DRY") != NULL;
#endif
#if FMPM_USB_TEST_FULL_LEVEL && !defined(PLAT_HOST)
    plat_usb_audio_full(1);
#endif
#if FMPM_FACTORY_REVERB || FMPM_FACTORY_EQ
    fmpm_effect_capture = NULL;
    fmpm_effect_parameters_dirty = true;
#endif
#if FMPM_FACTORY_MODULATION
    fmpm_modulation_dirty = true;
#endif
#if FMPM_FACTORY_REVERB
    fmpm_reverb_dirty = true;
#endif
#if FMPM_FACTORY_DELAY
    fmpm_delay_dirty = true;
    fmpm_delay_patch = NULL;
#endif
#if FMPM_FACTORY_EQ
    fmpm_eq_dirty = true;
#endif
    memset(&fmpm_audio, 0, sizeof(fmpm_audio));
#ifdef APP_TOUCH
    fmpm_audio.analog_keys = plat_analog_mask();
#endif
    fmpm_audio.last_wind_input = MIDI_INPUTS;
    fmpm_audio.controller_input = MIDI_INPUTS;
    memset(&fmpm_ui, 0, sizeof(fmpm_ui));
    memset(&fmpm_editor, 0, sizeof(fmpm_editor));
    fmpm_load_wind_setup();
    fmpm_audio.channel = (uint8_t)fmpm_midi_channel(fmpm_ui.channel, &fmpm_ui.controller);
    fmpm_audio.controller = fmpm_ui.controller;
    fmpm_publish_sysex_setup(&fmpm_ui.controller);
    fmpm_requests = (struct fmpm_panel_requests){
        .channel = fmpm_ui.channel, .octave = fmpm_ui.octave,
        .breath_curve = fmpm_ui.breath_curve, .breath_input = fmpm_ui.breath_input,
        .wx_expand = fmpm_ui.wx_expand, .controller = fmpm_ui.controller,
    };
    fmpm_audio.octave = fmpm_ui.octave;
    fmpm_audio.breath_curve = fmpm_ui.breath_curve;
    fmpm_audio.breath_input = fmpm_ui.breath_input;
    fmpm_audio.wx_expand = fmpm_ui.wx_expand;
    fmpm_audio.raw_bend_msb = fmpm_audio.wx_position = fmpm_audio.wx_target = 64;
    fmpm_audio.wx_frames = WX_STEP_FRAMES;
    fmpm_muted = fmpm_panic_pending = false;
#if FMPM_DEMO_PLAYBACK
    fmpm_demo.cursor = NULL;
#endif
#if FMPM_RENDER_PIPELINE && defined(FM1B_CACHE_RAM) && FM1B_CACHE_RAM >= 7
    const struct plat_cache_ram *cache = plat_cache_ram();
    fmpm_dsp_pressure_ram(cache->base, cache->bytes);
#endif
    fmpm_assets = fmpm_synth_assets(&factory_tables.typed, factory_initial, factory_post,
                                    factory_bank, sizeof(factory_bank));
    fmpm_audio.failed = fmpm_synth_init(&fmpm_voice, &fmpm_assets, fmpm_patch_scratch.data) != 0;
    fmpm_performance_cache_patches(&fmpm_voice.performance, &fmpm_patch_scratch);
    fmpm_voice.performance.xg_voices = factory_xg_voices;
    fmpm_voice.performance.xg_voice_count = sizeof(factory_xg_voices) / sizeof(factory_xg_voices[0]);
    fmpm_custom_ready = 0;
    fmpm_internal_head = fmpm_internal_tail = 0;
    fmpm_bulk_length = fmpm_bulk_sent = 0;
    fmpm_panel_dump.scope = 0;
    fmpm_current_exporting = false;
    app_custom_usb_reset();
    memset(fmpm_custom_revision, 0, sizeof(fmpm_custom_revision));
    fmpm_custom_extended = fmpm_custom_model_options = 0;
    for (unsigned slot = 0; slot < FMPM_CUSTOM_SLOTS; ++slot) {
        bool extended, has_model_options;
        fmpm_custom_slots[slot] = fmpm_load_custom_slot(slot, &extended, &has_model_options);
        if (fmpm_custom_slots[slot] && extended)
            fmpm_custom_extended |= (uint8_t)(1u << slot);
        if (has_model_options)
            fmpm_custom_model_options |= (uint8_t)(1u << slot);
    }
    for (unsigned group = 0; group < FMPM_INTERNAL_GROUPS; ++group)
        fmpm_internal_groups[group] = fmpm_load_internal_group(group);
    fmpm_voice.performance.internal_groups = fmpm_internal_groups;
    fmpm_voice.performance.internal_factory = factory_internal;
    fmpm_voice.performance.custom_voices = fmpm_custom_slots;
    fmpm_voice.performance.factory_custom = fmpm_voice.performance.internal_factory != NULL;
    fmpm_voice.performance.custom_edit_mask = fmpm_custom_extended;
    fmpm_voice.performance.custom_model_options_mask = fmpm_custom_model_options;
    fmpm_voice.performance.receive_channel = fmpm_audio.channel < FMPM_MIDI_ALL ? fmpm_audio.channel : 0;
    fmpm_voice.performance.xg_mode = fmpm_ui.controller.xg_mode != 0;
    fmpm_voice.performance.master_tuning = fmpm_ui.controller.master_tuning;
    fmpm_voice.performance.system_transpose = fmpm_ui.controller.system_transpose;
    fmpm_voice.performance.master_volume = fmpm_ui.controller.master_volume;
    fmpm_configure_breath(&fmpm_ui.controller, false);
    fmpm_audio.wind_breath = fmpm_audio.default_breath = fmpm_voice.performance.sources[BREATH_CC];
#if FM1B_CPU2
    plat_cpu2_set(1);
#endif
#if FM1B_BT_AUDIO && FMPM_RENDER_PIPELINE && !defined(PLAT_HOST)
    plat_bta_job_keep(1);
#endif
    fmpm_publish();
}

static void fmpm_update_note_owner(void)
{
    unsigned active = fmpm_voice.performance.active_note;
    if (active == NO_NOTE)
        fmpm_audio.sounding_inputs = 0;
    else if (fmpm_audio.note_inputs[active])
        fmpm_audio.sounding_inputs = fmpm_audio.note_inputs[active];
}

static void fmpm_clear_note_owners(void)
{
    fmpm_audio.playing_keys = 0;
    memset(fmpm_audio.note_inputs, 0, sizeof(fmpm_audio.note_inputs));
}

static void fmpm_restart_effects(void)
{
#if FMPM_FACTORY_REVERB || FMPM_FACTORY_EQ
    fmpm_effect_parameters_dirty = true;
#endif
#if FMPM_FACTORY_MODULATION
    fmpm_modulation_dirty = true;
#endif
#if FMPM_FACTORY_REVERB
    fmpm_reverb_dirty = true;
#endif
#if FMPM_FACTORY_EQ
    fmpm_eq_dirty = true;
#endif
#if FMPM_FACTORY_DELAY
    fmpm_delay_dirty = true;
#endif
}

static void fmpm_channel_message(uint8_t type, uint8_t first, uint8_t second)
{
    /* These controls only replace source values read by the next control tick.
     * Keep each update in MIDI order without dispatching a synth event. */
    struct fmpm_performance *perf = &fmpm_voice.performance;
    if (type == 0xe0) {
        fmpm_performance_set_bend(perf, first, second);
        return;
    }
    if (type == 0xb0 && first == BREATH_CC) {
        fmpm_performance_set_source(perf, BREATH_CC, second);
        return;
    }
    if (type == 0xd0) {
        fmpm_performance_set_source(perf, FMPM_SOURCE_CHANNEL_PRESSURE, first);
        return;
    }
    enum fmpm_channel_action action = FMPM_CHANNEL_UNCHANGED;
    if (type == 0xb0 && first >= 120)
        action = fmpm_channel_mode_action(perf, first, second);
    uint8_t status = type | perf->receive_channel;
    int result = type == 0xb0 ? fmpm_synth_control_change(&fmpm_voice, first, second) :
                               fmpm_synth_message(&fmpm_voice, status, first, second, NULL);
    fmpm_audio.failed |= result < 0;
    bool recalled = type == 0xc0 && result == 0;
    if (type == 0xc0 && result > 0 && perf->xg_mode) {
        fmpm_audio.xg_silent = true;
        fmpm_audio.failed |= fmpm_synth_control_change(&fmpm_voice, 120, 0) < 0;
        action = FMPM_CHANNEL_SILENCE;
    }
    if (recalled)
        fmpm_audio.xg_silent = false;
    if (recalled || action == FMPM_CHANNEL_SILENCE)
        fmpm_restart_effects();
    fmpm_update_note_owner();
    if (recalled || action != FMPM_CHANNEL_UNCHANGED)
        fmpm_clear_note_owners();
}

static void fmpm_receive_bend(uint8_t lsb, uint8_t msb)
{
    fmpm_audio.raw_bend_lsb = lsb;
    fmpm_audio.raw_bend_msb = msb;
    if (fmpm_audio.wx_expand)
        fmpm_audio.wx_target = factory_wx_expand[msb];
    else
        fmpm_channel_message(0xe0, lsb, msb);
}

static void fmpm_reset_bend(void)
{
    fmpm_audio.raw_bend_lsb = 0;
    fmpm_audio.raw_bend_msb = fmpm_audio.wx_position = fmpm_audio.wx_target = 64;
    fmpm_channel_message(0xe0, 0, 64);
}

static void fmpm_set_wx_expand(bool enabled)
{
    if (fmpm_audio.wx_expand == enabled)
        return;
    fmpm_audio.wx_expand = enabled;
    if (enabled) {
        fmpm_audio.wx_position = fmpm_audio.raw_bend_msb;
        fmpm_audio.wx_target = factory_wx_expand[fmpm_audio.raw_bend_msb];
        fmpm_audio.wx_frames = WX_STEP_FRAMES;
        unsigned bend = fmpm_wx_lip_bend(fmpm_audio.wx_position);
        fmpm_channel_message(0xe0, (uint8_t)(bend & 127), (uint8_t)(bend >> 7));
    } else {
        fmpm_channel_message(0xe0, fmpm_audio.raw_bend_lsb, fmpm_audio.raw_bend_msb);
    }
}

static unsigned fmpm_wx_render_count(unsigned count)
{
    if (!fmpm_audio.wx_expand
#if FMPM_DEMO_PLAYBACK
        || fmpm_demo.cursor
#endif
    )
        return count;
    if (fmpm_audio.wx_frames == 0) {
        fmpm_audio.wx_frames = WX_STEP_FRAMES;
        uint8_t current = fmpm_audio.wx_position;
        if (current != fmpm_audio.wx_target) {
            fmpm_audio.wx_position = fmpm_wx_lip_step(current, fmpm_audio.wx_target);
            unsigned bend = fmpm_wx_lip_bend(fmpm_audio.wx_position);
            fmpm_channel_message(0xe0, (uint8_t)(bend & 127), (uint8_t)(bend >> 7));
        }
    }
    if (count > fmpm_audio.wx_frames)
        count = fmpm_audio.wx_frames;
    fmpm_audio.wx_frames -= count;
    return count;
}

static uint8_t fmpm_wind_breath(void)
{
    uint8_t raw = fmpm_audio.wind_breath;
    if (fmpm_audio.wind_breath_unshaped)
        return raw;
    return factory_breath_curves[fmpm_audio.breath_curve + BREATH_CURVE_LIMIT][raw];
}

static bool fmpm_panel_sounding(void)
{
    return fmpm_voice.performance.active_note != NO_NOTE && !fmpm_audio.sounding_inputs;
}

static uint8_t fmpm_panel_breath(void)
{
#ifdef APP_TOUCH
    const struct fmpm_performance *perf = &fmpm_voice.performance;
    return fmpm_velocity_breath(fmpm_part_velocity(&perf->preset, perf->velocity));
#else
    return PANEL_BREATH;
#endif
}

static void fmpm_remember_wind(struct fmpm_wind_value *history, unsigned input, unsigned value)
{
    history->raw[input] = (uint16_t)value;
    unsigned prior = history->priority[input];
    if (prior == MIDI_INPUTS)
        return;
    /* Zero means no sample. Live ranks occupy consecutive positions ending
     * at MIDI_INPUTS. Shift newer samples down before adding this one. */
    for (unsigned i = 0; i < MIDI_INPUTS; ++i)
        history->priority[i] -= history->priority[i] > prior;
    history->priority[input] = MIDI_INPUTS;
}

static unsigned fmpm_latest_wind(const struct fmpm_wind_value *history, unsigned fallback)
{
    unsigned best = 0;
    for (unsigned i = 0; i < MIDI_INPUTS; ++i) {
        if (history->priority[i] > best) {
            best = history->priority[i];
            fallback = history->raw[i];
        }
    }
    return fallback;
}

static void fmpm_forget_wind(void)
{
    memset(fmpm_audio.breath_history.priority, 0, sizeof(fmpm_audio.breath_history.priority));
    memset(fmpm_audio.bend_history.priority, 0, sizeof(fmpm_audio.bend_history.priority));
    memset(fmpm_audio.hold_history.priority, 0, sizeof(fmpm_audio.hold_history.priority));
    memset(fmpm_audio.expression_history.priority, 0, sizeof(fmpm_audio.expression_history.priority));
    memset(fmpm_audio.pressure_history.priority, 0, sizeof(fmpm_audio.pressure_history.priority));
}

static bool fmpm_drop_wind_value(struct fmpm_wind_value *history, unsigned input)
{
    unsigned prior = history->priority[input];
    if (!prior)
        return false;
    /* Keep the surviving ranks packed so adding a source cannot age one to zero. */
    for (unsigned i = 0; i < MIDI_INPUTS; ++i)
        history->priority[i] += history->priority[i] != 0 && history->priority[i] < prior;
    history->priority[input] = 0;
    return true;
}

static void fmpm_reset_voice_controls(bool new_channel)
{
    for (unsigned i = 0; i < VOICE_CONTROL_COUNT; ++i) {
        if (new_channel || fmpm_voice_controls[i].reset_by_cc121)
            memset(fmpm_audio.voice_control_history[i].priority, 0,
                   sizeof(fmpm_audio.voice_control_history[i].priority));
        if (new_channel && !fmpm_voice_controls[i].reset_by_cc121)
            fmpm_channel_message(0xb0, fmpm_voice_controls[i].cc, fmpm_voice_controls[i].initial);
    }
}

static void fmpm_restore_voice_controls(unsigned input, bool reset)
{
    const struct fmpm_performance *perf = &fmpm_voice.performance;
    for (unsigned i = 0; i < VOICE_CONTROL_COUNT; ++i) {
        struct fmpm_wind_value *history = &fmpm_audio.voice_control_history[i];
        bool lost = fmpm_drop_wind_value(history, input);
        uint8_t cc = fmpm_voice_controls[i].cc;
        if ((lost || (reset && fmpm_voice_controls[i].reset_by_cc121)) &&
            (cc != 1 || perf->preset.part[FMPM_RECEIVE_MODULATION] != 0)) {
            uint8_t value = (uint8_t)fmpm_latest_wind(history, fmpm_voice_controls[i].initial);
            if (perf->sources[cc] != value)
                fmpm_channel_message(0xb0, cc, value);
        }
    }
}

static void fmpm_restore_wind(bool breath, bool bend, bool panel_playing)
{
    if (breath) {
        unsigned value = fmpm_latest_wind(&fmpm_audio.breath_history, fmpm_audio.default_breath);
        fmpm_audio.wind_breath = (uint8_t)(value & 127);
        fmpm_audio.wind_breath_unshaped = (value & WIND_BREATH_UNSHAPED) != 0;
        if (!panel_playing && fmpm_audio.controller.mode == FMPM_BREATH_WIND)
            fmpm_channel_message(0xb0, BREATH_CC, fmpm_wind_breath());
    }
    if (bend) {
        unsigned value = fmpm_latest_wind(&fmpm_audio.bend_history, WIND_BEND_UNSET);
        if (value == WIND_BEND_UNSET)
            fmpm_reset_bend();
        else
            fmpm_receive_bend((uint8_t)(value & 127), (uint8_t)(value >> 7));
    }
}

static void fmpm_stop_keys(void)
{
    if (fmpm_audio.playing_keys || fmpm_panel_sounding()) {
        static const uint32_t all_notes[4] = {UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX};
        fmpm_audio.failed |= fmpm_synth_discard_notes(&fmpm_voice, all_notes) < 0;
        fmpm_update_note_owner();
        fmpm_audio.playing_keys = 0;
    }
}

static unsigned fmpm_midi_channel(unsigned voice, const struct fmpm_controller_setup *ctl)
{
    if (!ctl->xg_mode)
        return voice;
    if (ctl->xg_part == FMPM_MIDI_ALL)
        return FMPM_MIDI_OFF;
    return ctl->xg_channel == FMPM_MIDI_ALL ? voice : ctl->xg_channel;
}

static void fmpm_apply_panel_requests(void)
{
    struct fmpm_panel_requests req = fmpm_requests;
    fmpm_requests.program_step = fmpm_requests.bank_step = 0;
    struct fmpm_performance *perf = &fmpm_voice.performance;
    if (fmpm_current_received == FMPM_CURRENT_COMPLETE) {
        if (fmpm_editor.phase == VOICE_EDITOR_CLOSED) {
            fmpm_current_draft.model_options = 0;
            int result = fmpm_synth_apply_current(&fmpm_voice, &fmpm_current_draft);
            fmpm_audio.failed |= result < 0;
            if (result == 0)
                fmpm_audio.xg_silent = false;
            fmpm_update_note_owner();
            fmpm_clear_note_owners();
            fmpm_restart_effects();
        }
        fmpm_current_received = 0;
    }
    unsigned channel = fmpm_midi_channel(req.channel, &req.controller);
    bool xg_mode = req.controller.xg_mode != 0;
    if (xg_mode != perf->xg_mode) {
        fmpm_audio.xg_silent = false;
        perf->xg_mode = xg_mode;
    }
    if (channel != fmpm_audio.channel) {
        fmpm_channel_message(0xb0, 120, 0);
        fmpm_audio.last_wind_input = MIDI_INPUTS;
        fmpm_audio.controller_input = MIDI_INPUTS;
        fmpm_audio.channel = (uint8_t)channel;
        perf->receive_channel = (uint8_t)(channel < FMPM_MIDI_ALL ? channel : 0);
        fmpm_forget_wind();
        fmpm_channel_message(0xb0, 121, 0);
        fmpm_reset_voice_controls(true);
        fmpm_reset_bend();
        fmpm_audio.wind_breath = perf->sources[BREATH_CC];
        fmpm_audio.wind_breath_unshaped = false;
        fmpm_audio.audition_breath = false;
        fmpm_audio.midi_seen = false;
    }
    if (req.octave != fmpm_audio.octave) {
        fmpm_stop_keys();
        fmpm_audio.octave = req.octave;
    }
    if (req.controller.mode == FMPM_BREATH_WIND && req.breath_input == FMPM_BREATH_CC11 &&
        (fmpm_audio.controller.mode != FMPM_BREATH_WIND || fmpm_audio.breath_input != FMPM_BREATH_CC11)) {
        memset(fmpm_audio.expression_history.priority, 0, sizeof(fmpm_audio.expression_history.priority));
        fmpm_channel_message(0xb0, EXPRESSION_CC, 127);
    }
    fmpm_audio.breath_input = req.breath_input;
    fmpm_set_wx_expand(req.wx_expand);
    if (memcmp(&req.controller, &fmpm_audio.controller, sizeof(req.controller)) != 0) {
        bool mode_changed = req.controller.mode != fmpm_audio.controller.mode;
        fmpm_audio.controller = req.controller;
        perf->master_tuning = req.controller.master_tuning;
        perf->system_transpose = req.controller.system_transpose;
        perf->master_volume = req.controller.master_volume;
        fmpm_configure_breath(&req.controller,
#if FMPM_DEMO_PLAYBACK
                             fmpm_demo.cursor != NULL
#else
                             false
#endif
        );
        if (mode_changed && req.controller.mode == FMPM_BREATH_WIND)
            fmpm_channel_message(0xb0, BREATH_CC, fmpm_wind_breath());
    }
    if (req.breath_curve != fmpm_audio.breath_curve) {
        fmpm_audio.breath_curve = req.breath_curve;
        if (!fmpm_audio.audition_breath && fmpm_audio.controller.mode == FMPM_BREATH_WIND)
            fmpm_channel_message(0xb0, BREATH_CC, fmpm_wind_breath());
    }
    if (req.factory_recall) {
        fmpm_requests.factory_recall = false;
        fmpm_audio.xg_silent = perf->xg_mode = false;
        perf->custom_edit_mask = fmpm_custom_extended;
        perf->custom_model_options_mask = fmpm_custom_model_options;
        fmpm_audio.failed |= fmpm_synth_select(&fmpm_voice, 0, 0, NULL) < 0;
        perf->sources[0] = 33;
        perf->sources[32] = 0;
        fmpm_update_note_owner();
        fmpm_clear_note_owners();
        fmpm_restart_effects();
    }
    if (req.bank_step || req.program_step) {
        uint8_t slots[FMPM_CUSTOM_SLOTS];
        int slot_count = 0, current_slot = 0;
        for (unsigned slot = 0; slot < FMPM_CUSTOM_SLOTS; ++slot) {
            if (!fmpm_custom_model_available(perf, slot))
                continue;
            if (perf->bank == FMPM_CUSTOM_BANK && perf->program == slot)
                current_slot = slot_count;
            slots[slot_count++] = (uint8_t)slot;
        }
        const uint8_t order[] = {0, 1,
#if FMPM_WINDLIST_COUNT
            FMPM_WINDLIST_BANK,
#endif
            FMPM_INTERNAL_BANK, FMPM_CUSTOM_BANK,
        };
        int banks = sizeof(order) - (slot_count == 0);
        unsigned current = 0;
        while (current + 1 < sizeof(order) && order[current] != perf->bank)
            ++current;
        uint8_t bank = order[(current + req.bank_step + FMPM_BANK_STEPS) % banks];
        uint8_t program = (uint8_t)((perf->program + (unsigned)req.program_step) & 127u);
        if (bank == FMPM_INTERNAL_BANK)
            program &= FMPM_INTERNAL_SLOTS - 1;
#if FMPM_WINDLIST_COUNT
        if (bank == FMPM_WINDLIST_BANK) {
            int base = perf->program % FMPM_WINDLIST_COUNT;
            program = (uint8_t)((base + req.program_step % FMPM_WINDLIST_COUNT + FMPM_WINDLIST_COUNT) %
                                FMPM_WINDLIST_COUNT);
        }
#endif
        if (bank == FMPM_CUSTOM_BANK) {
            int step = req.program_step % slot_count;
            program = slots[(current_slot + step + slot_count) % slot_count];
        }
        if (bank == perf->bank && program == perf->program)
            return;
        int result = fmpm_synth_select(&fmpm_voice, bank, program, NULL);
        if (result == 0) {
            perf->sources[0] = 33;
            perf->sources[32] = fmpm_midi_bank_lsb(bank);
            fmpm_audio.xg_silent = false;
            fmpm_update_note_owner();
            fmpm_clear_note_owners();
            fmpm_restart_effects();
        }
        fmpm_audio.failed |= result != 0;
    }
}

/* Undefined MIDI status F4 carries an internal edit and its group in the CIN nibble. */
enum { FMPM_VOICE_EDIT_STATUS = 0xf4 };

#if FMPM_CUSTOM_EFFECTS
enum { FMPM_EFFECT_EDIT_GROUP = 3, FMPM_EFFECT_EDIT_PAIR_STATUS = 0xf5 };
static const uint8_t fmpm_effect_pairs[] = {0, 20, 41, 43, 45, 47, 49, 51, 53, 55, 57, 59, 61, 80};

static uint32_t fmpm_effect_edit_packet(const uint8_t *frame, uint32_t size)
{
    if ((size != 9 && size != 10) || frame[0] != 0xf0 || frame[1] != 0x43 ||
        (frame[2] & 0xf0) != 0x10 || frame[3] != 0x57 || frame[size - 1] != 0xf7 ||
        frame[7] > 127 || (size == 10 && frame[8] > 127))
        return 0;
    unsigned address = frame[6], offset;
    bool pair;
    if (frame[4] == 2 && frame[5] == 1) {
        if (address <= 0x0d)
            offset = address;
        else if (address >= 0x10 && address <= 0x15)
            offset = address - 2;
        else if (address >= 0x20 && address <= 0x2e)
            offset = address - 0x20 + 20;
        else if (address >= 0x30 && address <= 0x35)
            offset = address - 0x30 + 35;
        else if (address >= 0x40 && address <= 0x5b)
            offset = address - 0x40 + 41;
        else if (address == 0x5e || address == 0x5f)
            offset = address - 0x40 + 41;
        else if (address >= 0x70 && address <= 0x75)
            offset = address - 0x70 + 74;
        else
            return 0;
        pair = address == 0 || address == 0x20 || (address >= 0x40 && address <= 0x54 && !(address & 1));
        if (address == 1 || address == 0x21 || (address >= 0x41 && address <= 0x55 && (address & 1)))
            return 0;
    } else if (frame[4] == 3 && frame[5] == 0) {
        if (address <= 0x11 && address != 1)
            offset = 80 + address;
        else if (address >= 0x20 && address <= 0x25)
            offset = 98 + address - 0x20;
        else
            return 0;
        pair = address == 0;
    } else {
        return 0;
    }
    if ((size == 10) != pair)
        return 0;
    if (pair) {
        /* CIN indexes the supported two-byte destinations. */
        for (unsigned i = 0; i < sizeof(fmpm_effect_pairs); ++i)
            if (offset == fmpm_effect_pairs[i])
                return (uint32_t)frame[7] << 16 | (uint32_t)frame[8] << 24 | FMPM_EFFECT_EDIT_PAIR_STATUS << 8 | i;
        return 0;
    }
    return (uint32_t)frame[7] << 24 | offset << 16 | FMPM_VOICE_EDIT_STATUS << 8 | FMPM_EFFECT_EDIT_GROUP;
}
#endif

static uint32_t fmpm_decode_voice_edit(const uint8_t *frame, uint32_t size)
{
#if FMPM_CUSTOM_EFFECTS
    uint32_t packet = fmpm_effect_edit_packet(frame, size);
    if (packet)
        return packet;
#endif
    struct fmpm_voice_edit edit;
    if (!fmpm_voice_edit_message(frame, size, &edit))
        return 0;
    return (uint32_t)edit.value << 24 | (uint32_t)edit.address << 16 | FMPM_VOICE_EDIT_STATUS << 8 | edit.group;
}

#include "controller_sysex.inc"

static bool fmpm_apply_midi_edit(uint32_t packet, uint8_t status, uint8_t a, uint8_t b)
{
#if FMPM_CUSTOM_EFFECTS
    uint8_t group = packet & 15u;
    bool pair = status == FMPM_EFFECT_EDIT_PAIR_STATUS && group < sizeof(fmpm_effect_pairs);
    if (pair || (status == FMPM_VOICE_EDIT_STATUS && group == FMPM_EFFECT_EDIT_GROUP)) {
        uint8_t *effects = fmpm_voice.performance.preset.effects;
        unsigned offset = pair ? fmpm_effect_pairs[group] : a;
        uint8_t first = pair ? a : b;
        if (first < 128 && b < 128 && offset < sizeof(fmpm_voice.performance.preset.effects) - pair &&
            (effects[offset] != first || (pair && effects[offset + 1] != b))) {
            effects[offset] = first;
            if (pair) {
                effects[offset + 1] = b;
                if (offset == 80 && first == 76 && b == 0) {
                    /* H8 reloads the distortion-slot EQ defaults when
                     * selecting the algorithm, including in GuitHero. */
                    static const uint8_t defaults[] = {70, 34, 60, 10, 70, 28, 46, 0, 0, 127};
                    memcpy(effects + 82, defaults, sizeof(defaults));
                    effects[98] = 0;
                }
            }
            fmpm_effect_parameters_dirty = true;
            /* Leave unrelated tails running. Reverb owns the start of
             * the shared delay region, so changing it can move Variation. */
            bool reverb_parameters = offset < 20 && offset != 12 && offset != 13;
            bool chorus_parameters = offset >= 20 && offset < 41 && (offset < 32 || offset > 34);
            bool variation_parameters = offset >= 41 && offset < 80 && (offset < 63 || offset > 66);
            if (reverb_parameters || ((offset == 12 || offset == 13) && !fmpm_reverb_active)) {
                fmpm_reverb_dirty = true;
                fmpm_delay_dirty = true;
                fmpm_modulation_dirty = true;
            }
            if (chorus_parameters || variation_parameters)
                fmpm_modulation_dirty = true;
            if (variation_parameters)
                fmpm_delay_dirty = true;
            if (variation_parameters || offset >= 80)
                fmpm_eq_dirty = true;
        }
        return true;
    }
#endif
    if (status == FMPM_XG_EDIT_STATUS) {
        unsigned part = packet & 15u;
        unsigned active = fmpm_voice.performance.xg_mode ? fmpm_audio.controller.xg_part : 0;
        if (part == active) {
            struct fmpm_voice_edit edit = {a & 128u ? FMPM_VOICE_EDIT_MISC : FMPM_VOICE_EDIT_PART, a & 127u, b};
            fmpm_synth_voice_edit(&fmpm_voice, edit);
        }
        return true;
    }
    if (status == FMPM_VOICE_EDIT_STATUS) {
        struct fmpm_voice_edit edit = {(uint8_t)(packet & 15u), a, b};
        fmpm_synth_voice_edit(&fmpm_voice, edit);
        return true;
    }
    return false;
}

static bool fmpm_midi_message_allowed(uint8_t type, uint8_t a, uint8_t b, bool expression)
{
    const struct fmpm_preset *preset = &fmpm_voice.performance.preset;
    const uint8_t *part = preset->part;
    return !(((type == 0x80 || type == 0x90) && !fmpm_midi_note_allowed(preset, a, type == 0x90 ? b : 0)) ||
            (type == 0xb0 && (part[FMPM_RECEIVE_CC] == 0 || (a == 64 && part[FMPM_RECEIVE_HOLD] == 0))) ||
            (type == 0xb0 && a == 1 && part[FMPM_RECEIVE_MODULATION] == 0) ||
            (expression && part[FMPM_RECEIVE_EXPRESSION] == 0) ||
            (type == 0xc0 && part[FMPM_RECEIVE_PROGRAM] == 0) ||
            (type == 0xd0 && part[FMPM_RECEIVE_PRESSURE] == 0) ||
            (type == 0xe0 && part[FMPM_RECEIVE_BEND] == 0));
}

#if FMPM_NOISE_WORKER && !defined(PLAT_HOST)
uint32_t fmpm_test_tone_ticks, fmpm_test_worker_ticks, fmpm_test_wait_ticks;
uint32_t fmpm_test_breath_midi, fmpm_test_bend_midi;
static bool fmpm_noise_worker_armed;
#endif

static void fmpm_read_midi(void)
{
    uint32_t packet;
    int port;
    /* This bounds callback work while leaving surplus packets in fm1-base's queue. */
    for (unsigned i = 0; i < 32 && !fmpm_audio.failed && plat_midi_in(&packet, &port); ++i) {
#if FMPM_DEMO_PLAYBACK
        if (fmpm_demo.cursor)
            continue;
#endif
        uint8_t status = (uint8_t)(packet >> 8);
        uint8_t type = status & 0xf0;
        uint8_t a = (uint8_t)(packet >> 16), b = (uint8_t)(packet >> 24);
        if (port < 0 || port >= NPORTS)
            continue;
#if FMPM_NOISE_WORKER && !defined(PLAT_HOST)
        /* Test activation is volatile. After reset the USB port can come up
         * with the ordinary renderer before another diagnostic is started. */
        if (port == PORT_USB && status == 0xb0 && a == 119 && (b == 102 || b == 111 || b == 0)) {
            fmpm_noise_worker_armed = b != 0;
            if (b) {
                fmpm_requests.breath_input = b == 111 ? FMPM_BREATH_CC11 : FMPM_BREATH_CC2;
                fmpm_ui.breath_input = fmpm_requests.breath_input;
                fmpm_apply_panel_requests();
                if (fmpm_audio.breath_input == fmpm_requests.breath_input)
                    plat_midi_out(0x0077b00bu | (uint32_t)b << 24);
            }
            continue;
        }
#endif
#if FMPM_NOISE_WORKER && !defined(PLAT_HOST)
        if (fmpm_noise_worker_armed && port == PORT_USB) {
            uint8_t breath = fmpm_audio.breath_input == FMPM_BREATH_CC11 ? EXPRESSION_CC : BREATH_CC;
            fmpm_test_breath_midi += type == 0xb0 && a == breath;
            fmpm_test_bend_midi += type == 0xe0;
        }
#endif
        unsigned input = port == PORT_BLE && plat_midi_in_from() == TO_BLE_DEV ?
                         MIDI_BLE_DEVICE : (unsigned)port;
        if (port == PORT_BLE && !(fmpm_audio.ble_connected & (1u << input)))
            continue;
        if (status == 0xfe)
            fmpm_audio.active_sense[input].armed = true;
        uint32_t now = plat_ms();
        if (fmpm_audio.active_sense[input].armed)
            fmpm_audio.active_sense[input].last_ms = now;
        if (port != PORT_BLE && fmpm_apply_midi_edit(packet, status, a, b))
            continue;
        if (status == FMPM_SYSTEM_EDIT_STATUS && port != PORT_BLE) {
            if (fmpm_sysex_allowed((uint8_t)(packet & 15))) {
                if (a & FMPM_EDIT_TUNE)
                    fmpm_system_edit(0, (unsigned)b * 128u + (a & 127u));
                else if (a >= FMPM_XG_ASSIGN && a < FMPM_XG_CHANNEL + 16)
                    fmpm_xg_part_edit(a, b);
                else
                    fmpm_system_edit(a, b);
            }
            continue;
        }
        if (type < 0x80 || type > 0xe0 || a > 127 || b > 127)
            continue;
        uint8_t channel = status & 15;
        const bool own_channel = fmpm_audio.channel == FMPM_MIDI_ALL || channel == fmpm_audio.channel;
        const bool wind_mode = fmpm_audio.controller.mode == FMPM_BREATH_WIND;
        const bool cc11_breath = wind_mode && fmpm_audio.breath_input == FMPM_BREATH_CC11;
        bool expression = type == 0xb0 && a == EXPRESSION_CC && !cc11_breath;
        bool allowed = own_channel && fmpm_midi_message_allowed(type, a, b, expression);
        if (fmpm_audio.controller.thru && (!fmpm_voice.performance.xg_mode || !allowed || type == 0xa0))
            fmpm_forward_midi(packet, type, channel);
        if (!allowed || (fmpm_audio.xg_silent && type == 0x90 && b != 0))
            continue;

        fmpm_audio.midi_port = (uint8_t)port;
        fmpm_audio.midi_seen = true;
        fmpm_audio.midi_at = now;
        bool unshaped_breath = false;
        if (expression)
            fmpm_remember_wind(&fmpm_audio.expression_history, input, b);
        if (type == 0xd0)
            fmpm_remember_wind(&fmpm_audio.pressure_history, input, a);
        if (type == 0xb0 && cc11_breath) {
            if (a == BREATH_CC)
                continue;
            if (a == EXPRESSION_CC)
                a = BREATH_CC;
        } else if (type == 0xb0 && a == EXPRESSION_CC && wind_mode &&
                   fmpm_audio.breath_input == FMPM_BREATH_YAMAHA &&
                   fmpm_expression_is_breath(&fmpm_voice.performance.preset)) {
            /* The native CC11 handler stores expression and copies its raw value. */
            fmpm_channel_message(0xb0, EXPRESSION_CC, b);
            unshaped_breath = true;
            a = BREATH_CC;
        }
        if (type == 0xb0 || type == 0xd0 || type == 0xe0)
            fmpm_audio.controller_input = (uint8_t)input;
        if (type == 0xb0 && a == BREATH_CC) {
            fmpm_remember_wind(&fmpm_audio.breath_history, input, b | (unshaped_breath ? WIND_BREATH_UNSHAPED : 0));
            fmpm_audio.wind_breath = b;
            fmpm_audio.wind_breath_unshaped = unshaped_breath;
            if (fmpm_audio.playing_keys || fmpm_panel_sounding() || !wind_mode)
                continue;
            fmpm_audio.audition_breath = false;
            b = fmpm_wind_breath();
        } else if (type == 0xb0 && a <= 16) {
            for (unsigned control = 0; control < VOICE_CONTROL_COUNT; ++control) {
                if (a == fmpm_voice_controls[control].cc) {
                    fmpm_remember_wind(&fmpm_audio.voice_control_history[control], input, b);
                    break;
                }
            }
        }
        if (type == 0x90 && b != 0) {
            fmpm_stop_keys();
            fmpm_audio.note_inputs[a] |= (uint8_t)(1u << input);
            fmpm_audio.last_wind_input = (uint8_t)input;
            if (fmpm_audio.audition_breath) {
                if (fmpm_audio.controller.mode == FMPM_BREATH_WIND)
                    fmpm_channel_message(0xb0, BREATH_CC, fmpm_wind_breath());
                fmpm_audio.audition_breath = false;
            }
        } else if (type == 0x80 || type == 0x90) {
            uint8_t other = fmpm_audio.note_inputs[a];
            uint8_t from = (uint8_t)(1u << input);
            fmpm_audio.note_inputs[a] = other & (uint8_t)~from;
            if ((other & from) == 0 || fmpm_audio.note_inputs[a] != 0) {
                fmpm_update_note_owner();
                continue;
            }
        }
        if (type == 0xe0) {
            fmpm_remember_wind(&fmpm_audio.bend_history, input, a | ((unsigned)b << 7));
            fmpm_receive_bend(a, b);
        } else {
            fmpm_channel_message(type, a, b);
            if (type == 0xc0)
                fmpm_follow_xg_program(channel, a);
        }
        if (type == 0xb0 && a == 64) {
            /* A pedal-up message applies to the shared MIDI channel. */
            if (b >= 64)
                fmpm_remember_wind(&fmpm_audio.hold_history, input, b);
            else
                memset(fmpm_audio.hold_history.priority, 0, sizeof(fmpm_audio.hold_history.priority));
        }
        if (type == 0xb0 && a == 121 && b == 0) {
            fmpm_forget_wind();
            fmpm_reset_voice_controls(false);
            if (fmpm_audio.wx_expand)
                fmpm_reset_bend();
            else
                fmpm_audio.raw_bend_msb = 64;
            fmpm_audio.wind_breath = fmpm_voice.performance.sources[BREATH_CC];
            fmpm_audio.wind_breath_unshaped = false;
            if (fmpm_panel_sounding())
                fmpm_channel_message(0xb0, BREATH_CC, fmpm_panel_breath());
        }
    }
}

#if FMPM_DEMO_PLAYBACK
static uint32_t fmpm_panel_keys(void);

static void fmpm_demo_recall(const uint8_t *const *voices, uint8_t bank, uint8_t program)
{
    struct fmpm_performance *perf = &fmpm_voice.performance;
    fmpm_patch_scratch.group = 0;
    fmpm_audio.failed = fmpm_synth_init(&fmpm_voice, &fmpm_assets, fmpm_patch_scratch.data) != 0;
    fmpm_performance_cache_patches(perf, &fmpm_patch_scratch);
    perf->xg_voices = factory_xg_voices;
    perf->xg_voice_count = sizeof(factory_xg_voices) / sizeof(factory_xg_voices[0]);
    perf->custom_voices = voices;
    perf->internal_factory = factory_internal;
    perf->factory_custom = voices == fmpm_custom_slots && perf->internal_factory != NULL;
    if (voices == fmpm_custom_slots) {
        perf->master_tuning = fmpm_audio.controller.master_tuning;
        perf->system_transpose = fmpm_audio.controller.system_transpose;
        perf->master_volume = fmpm_audio.controller.master_volume;
        perf->xg_mode = fmpm_audio.controller.xg_mode != 0;
    }
    perf->internal_groups = fmpm_internal_groups;
    perf->custom_edit_mask = voices == fmpm_custom_slots ? fmpm_custom_extended : 0;
    perf->custom_model_options_mask = voices == fmpm_custom_slots ? fmpm_custom_model_options : 0;
    perf->receive_channel = fmpm_audio.channel < FMPM_MIDI_ALL ? fmpm_audio.channel : 0;
    fmpm_configure_breath(&fmpm_audio.controller, fmpm_demo.cursor != NULL);
    if (!fmpm_audio.failed && (bank || program))
        fmpm_audio.failed = fmpm_synth_select(&fmpm_voice, bank, program, NULL) != 0;
    perf->sources[0] = 33;
    perf->sources[32] = fmpm_midi_bank_lsb(bank);
    fmpm_clear_note_owners();
    fmpm_forget_wind();
    memset(fmpm_audio.active_sense, 0, sizeof(fmpm_audio.active_sense));
    fmpm_audio.last_wind_input = fmpm_audio.controller_input = MIDI_INPUTS;
    fmpm_audio.wind_breath = perf->sources[BREATH_CC];
    fmpm_audio.wind_breath_unshaped = fmpm_audio.audition_breath = false;
    fmpm_audio.midi_seen = false;
    fmpm_reset_bend();
    fmpm_audio.wx_frames = WX_STEP_FRAMES;
    fmpm_audio.keys = fmpm_panel_keys();
    fmpm_restart_effects();
}

static void fmpm_demo_stop(void)
{
    if (!fmpm_demo.cursor)
        return;
    fmpm_demo.cursor = NULL;
    fmpm_demo_recall(fmpm_custom_slots, fmpm_demo.bank, fmpm_demo.program);
}

static void fmpm_demo_advance(void)
{
    unsigned delta = 0, shift = 0;
    uint8_t byte;
    do {
        byte = *fmpm_demo.cursor++;
        delta |= (unsigned)(byte & 127) << shift;
        shift += 7;
    } while (byte & 128);
    fmpm_demo.due += delta * DEMO_TICK_UNITS;
}

static void fmpm_demo_start(unsigned index)
{
    const struct fmpm_demo_song *song = &demo_songs[index];
    if (!song->events)
        return;
#if FMPM_ROM_ONLY
    const uint8_t *score = factory_bank + song->score;
    const uint8_t *voice = song->voice ? factory_bank + song->voice : NULL;
#else
    const uint8_t *score = song->score;
    const uint8_t *voice = song->voice;
#endif
    if (!fmpm_demo.cursor) {
        fmpm_demo.bank = fmpm_voice.performance.bank;
        fmpm_demo.program = fmpm_voice.performance.program;
    }
    fmpm_demo.cursor = score;
    fmpm_demo.remaining = song->events;
    fmpm_demo.elapsed = fmpm_demo.due = 0;
    fmpm_demo_voices[0] = voice;
    fmpm_demo_recall(fmpm_demo_voices, voice ? FMPM_CUSTOM_BANK : 0, 0);
    fmpm_demo_advance();
}

static void fmpm_demo_play(unsigned frames)
{
    for (unsigned i = 0; i < 32 && fmpm_demo.due <= fmpm_demo.elapsed; ++i) {
        if (!fmpm_demo.remaining) {
            fmpm_demo_stop();
            return;
        }
        const uint8_t *event = fmpm_demo.cursor;
        uint8_t type = *event++;
        if (type == 0xf0) {
            unsigned size = *event++;
            uint32_t packet = fmpm_decode_voice_edit(event, size);
            fmpm_apply_midi_edit(packet, (uint8_t)(packet >> 8),
                                 (uint8_t)(packet >> 16), (uint8_t)(packet >> 24));
            event += size;
        } else {
            uint8_t a = type, b = 0;
            if (type < 128) {
                type = 0xb0;
                b = *event++;
            } else {
                a = *event++;
                if (type == 0x90 || type == 0xe0 || type == 0x81)
                    b = *event++;
                if (type == 0x81)
                    type = 0x80;
            }
            if (fmpm_midi_message_allowed(type, a, b, type == 0xb0 && a == EXPRESSION_CC))
                fmpm_channel_message(type, a, b);
        }
        fmpm_demo.cursor = event;
        if (--fmpm_demo.remaining)
            fmpm_demo_advance();
        else
            fmpm_demo.due += DEMO_TAIL_TICKS * DEMO_TICK_UNITS;
    }
    fmpm_demo.elapsed += frames * DEMO_FRAME_UNITS;
}
#endif

static void fmpm_drop_input(unsigned input, bool immediate)
{
    uint8_t mask = (uint8_t)(1u << input);
    unsigned active = fmpm_voice.performance.active_note;
    uint32_t discarded[4] = {0};
    bool other_held = false, input_held = false;
    bool input_sounding = fmpm_audio.sounding_inputs == mask;
    fmpm_audio.active_sense[input].armed = false;
    for (unsigned note = 0; note < 128; ++note) {
        uint8_t sources = fmpm_audio.note_inputs[note];
        input_held |= (sources & mask) != 0;
        other_held |= (sources & (uint8_t)~mask) != 0;
        fmpm_audio.note_inputs[note] = sources & (uint8_t)~mask;
        if (sources == mask || (note == active && input_sounding))
            discarded[note / 32] |= UINT32_C(1) << (note % 32);
    }
    fmpm_audio.sounding_inputs &= (uint8_t)~mask;
    bool controllers_expired = immediate && fmpm_audio.controller_input == input;
    bool panel_playing = fmpm_audio.playing_keys || (!input_sounding && fmpm_panel_sounding());
    bool lost_breath = fmpm_drop_wind_value(&fmpm_audio.breath_history, input);
    bool lost_bend = fmpm_drop_wind_value(&fmpm_audio.bend_history, input);
    bool lost_expression = fmpm_drop_wind_value(&fmpm_audio.expression_history, input);
    bool lost_pressure = fmpm_drop_wind_value(&fmpm_audio.pressure_history, input);
    struct fmpm_wind_value *hold_history = &fmpm_audio.hold_history;
    uint8_t current_hold = fmpm_voice.performance.sources[64];
    uint8_t hold = current_hold;
    if (fmpm_drop_wind_value(hold_history, input))
        hold = (uint8_t)fmpm_latest_wind(hold_history, 0);
    bool reset = immediate && !other_held && !fmpm_audio.sounding_inputs && !panel_playing &&
                 (input_held || input_sounding || fmpm_audio.last_wind_input == input || controllers_expired);
    if (reset) {
        fmpm_channel_message(0xb0, 120, 0);
        fmpm_channel_message(0xb0, 121, 0);
        if (hold >= 64)
            fmpm_channel_message(0xb0, 64, hold);
        fmpm_reset_bend();
    }
    if ((lost_expression || reset) && fmpm_voice.performance.preset.part[FMPM_RECEIVE_EXPRESSION] != 0)
        fmpm_channel_message(0xb0, EXPRESSION_CC,
                             (uint8_t)fmpm_latest_wind(&fmpm_audio.expression_history, 127));
    if ((lost_pressure || reset) && fmpm_voice.performance.preset.part[FMPM_RECEIVE_PRESSURE] != 0)
        fmpm_channel_message(0xd0, (uint8_t)fmpm_latest_wind(&fmpm_audio.pressure_history, 0), 0);
    fmpm_restore_voice_controls(input, reset);
    fmpm_restore_wind(lost_breath || reset, lost_bend || reset, panel_playing);
    if (!reset) {
        fmpm_audio.failed |= fmpm_synth_discard_notes(&fmpm_voice, discarded) < 0;
        fmpm_update_note_owner();
        if (hold != current_hold)
            fmpm_channel_message(0xb0, 64, hold);
    }
    if (fmpm_audio.controller_input == input)
        fmpm_audio.controller_input = MIDI_INPUTS;
    if (fmpm_audio.last_wind_input == input)
        fmpm_audio.last_wind_input = MIDI_INPUTS;
}

static void fmpm_check_active_sense(void)
{
    uint32_t now = plat_ms();
    for (unsigned input = 0; input < MIDI_INPUTS; ++input) {
        if (fmpm_audio.active_sense[input].armed && now - fmpm_audio.active_sense[input].last_ms >= ACTIVE_SENSE_MS)
            fmpm_drop_input(input, true);
    }
}

static void fmpm_check_ble_inputs(void)
{
    /* The peripheral can receive MIDI before the computer subscribes to output.
     * Check links before draining MIDI so a queued note cannot revive a lost link. */
    uint8_t connected = plat_ble_linked() ? 1u << PORT_BLE : 0;
#if FM1B_BLE_CENTRAL
    if (btdev_ready())
        connected |= 1u << MIDI_BLE_DEVICE;
#endif
    uint8_t disconnected = fmpm_audio.ble_connected & (uint8_t)~connected;
    fmpm_audio.ble_connected = connected;
    if (disconnected & (1u << MIDI_BLE_DEVICE))
        fmpm_drop_input(MIDI_BLE_DEVICE, false);
    if (disconnected & (1u << PORT_BLE))
        fmpm_drop_input(PORT_BLE, false);
}

static uint32_t fmpm_panel_keys(void)
{
    uint32_t keys = plat_keys();
#ifdef APP_TOUCH
    /* Consume velocity events in the audio callback without polling pressure. */
    touch_ev_t event;
    for (unsigned count = 0; count < 2 * NKEYS && touch_take(&event); ++count) {
        uint32_t bit = 1u << event.key;
        if (event.type == TOUCH_PRESS) {
            fmpm_audio.sensed_keys |= bit;
            fmpm_audio.sensed_velocity[event.key] = event.vel;
        } else {
            fmpm_audio.sensed_keys &= ~bit;
            fmpm_audio.sensed_velocity[event.key] = 0;
        }
    }
    keys = (keys & ~fmpm_audio.analog_keys) | fmpm_audio.sensed_keys | plat_remote_keys();
#endif
    return keys;
}

static void fmpm_panel_note(uint8_t note, unsigned key, bool pressed)
{
    if (pressed && fmpm_audio.xg_silent)
        return;
    uint8_t velocity = pressed ? PANEL_VELOCITY : 0;
#ifdef APP_TOUCH
    const bool velocity_breath = true;
    if (pressed) {
        uint8_t measured = (fmpm_audio.analog_keys & (1u << key)) ?
                           fmpm_audio.sensed_velocity[key] : touch_vel_contact(key);
        if (measured)
            velocity = measured;
    }
#else
    const bool velocity_breath = false;
    (void)key;
#endif
    fmpm_audio.failed |= fmpm_synth_keyboard_note(&fmpm_voice, note, velocity, velocity_breath) < 0;
    fmpm_update_note_owner();
}

static void fmpm_read_keys(void)
{
    uint32_t keys = fmpm_panel_keys();
    uint32_t released = fmpm_audio.playing_keys & ~keys;
    uint32_t pressed = keys & ~fmpm_audio.keys;
    fmpm_audio.keys = keys;

    /* A held external note takes priority. A panel key held during the
     * external phrase can audition again on its next press. */
    if (fmpm_audio.sounding_inputs || (!released && !pressed))
        return;
    if (!fmpm_audio.playing_keys) {
        for (unsigned note = 0; note < 128; ++note)
            if (fmpm_audio.note_inputs[note])
                return;
    }
    for (unsigned i = 0; i < NKEYS; ++i) {
        uint32_t bit = 1u << i;
        uint8_t note = (uint8_t)(FIRST_KEY + (int)i + 12 * fmpm_audio.octave);
        if (released & bit) {
            fmpm_panel_note(note, i, false);
            fmpm_audio.playing_keys &= ~bit;
        }
        if (pressed & bit) {
            if (!fmpm_panel_sounding()) {
#ifndef APP_TOUCH
                if (fmpm_audio.controller.mode == FMPM_BREATH_WIND)
                    fmpm_channel_message(0xb0, BREATH_CC, PANEL_BREATH);
#endif
                fmpm_audio.last_wind_input = MIDI_INPUTS;
                fmpm_audio.audition_breath = true;
            }
            fmpm_panel_note(note, i, true);
            fmpm_audio.playing_keys |= bit;
        }
    }
}

#if FMPM_FACTORY_EQ
static bool fmpm_custom_eq(struct fmpm_insert_eq *eq, const uint8_t *effect, unsigned stride)
{
    uint8_t parameters[7];
    for (unsigned i = 0; i < sizeof(parameters); ++i)
        parameters[i] = effect[i * stride];
    uint16_t words[FMPM_NATIVE_INSERT_WORDS];
    if (!fmpm_native_eq_words(&native_eq_tables, parameters, words))
        return false;
    fmpm_insert_eq_init(eq, words);
    return true;
}

#if FMPM_CUSTOM_EFFECTS && (FMPM_FACTORY_SOFTWARE_DRIVE || FMPM_FACTORY_SOFTWARE_AMP)
static float fmpm_mixer_gain(unsigned code);

static void fmpm_edited_drive_mix(unsigned balance, float *dry, float *wet)
{
    uint8_t codes[2];
    fmpm_delay_mix_codes(balance, codes);
    *dry = fmpm_mixer_gain(codes[0]);
    *wet = fmpm_mixer_gain(codes[1]);
}
#endif

/* Yamaha routes its mono distortion/EQ insert ahead of the effect sends. */
static void fmpm_apply_inserts(float *mono, unsigned frames)
{
    const struct fmpm_performance *perf = &fmpm_voice.performance;
    fmpm_resolve_effects(perf->preset.effects);
    if (fmpm_eq_dirty) {
        fmpm_eq_dirty = false;
        fmpm_custom_variation_eq_active = false;
#if FMPM_CUSTOM_EFFECTS
        fmpm_stereo_eq_active = false;
#endif
        if (!fmpm_effect_capture) {
            const uint8_t *effects = perf->preset.effects;
            fmpm_eq_active = effects[80] == 76 && effects[92] == 0 &&
                fmpm_custom_eq(&fmpm_eq, effects + 82, 1);
            fmpm_custom_variation_eq_active = effects[41] == 76 && effects[67] == 0 && effects[68] == 0 &&
                fmpm_custom_eq(&fmpm_custom_variation_eq, effects + 44, 2);
#if FMPM_CUSTOM_EFFECTS
            if (effects[41] == 77 && effects[42] == 0 && effects[68] == 0 && effects[67] <= 1) {
                const uint8_t parameters[] = {effects[46], effects[74], effects[75], effects[76],
                                              effects[50], effects[44], effects[48]};
                uint16_t words[FMPM_NATIVE_CHORUS_WORDS];
                fmpm_stereo_eq_active = fmpm_native_stereo_eq_words(&native_eq_tables, parameters, words);
                if (fmpm_stereo_eq_active) {
                    fmpm_chorus_eq_init(&fmpm_stereo_eq[0], words);
                    fmpm_stereo_eq[1] = fmpm_stereo_eq[0];
                }
            }
#endif
        } else {
            unsigned row = fmpm_effect_capture->eq;
            fmpm_eq_active = row != 0;
            if (fmpm_eq_active)
                fmpm_insert_eq_init(&fmpm_eq, factory_eq_words[row - 1]);
        }
#if FMPM_FACTORY_SOFTWARE_DRIVE
        unsigned drive_row = fmpm_effect_capture ? fmpm_effect_capture->drive : 0;
#if FMPM_CUSTOM_EFFECTS
        const uint8_t *effects = perf->preset.effects;
        unsigned drive_code = 0, drive_level = 0, drive_balance = 0, drive_type = 0;
        bool edit_drive = false;
        if (!fmpm_effect_capture) {
            drive_row = FMPM_FIND_EFFECT(effects, custom_drive_lookup);
            if (!drive_row)
                drive_row = FMPM_FIND_EFFECT(effects, custom_variation_drive_lookup);
            if (!drive_row && (effects[80] == 73 || effects[80] == 74)) {
                drive_row = FMPM_FIND_EFFECT_CONTROLS(effects, custom_drive_lookup, FMPM_EDIT_MONO_DRIVE);
                if (drive_row) {
                    drive_code = effects[82];
                    drive_level = effects[86];
                    drive_balance = effects[91];
                    drive_type = effects[80];
                    edit_drive = true;
                }
            }
            if (!drive_row && (effects[41] == 73 || effects[41] == 74)) {
                drive_row = FMPM_FIND_EFFECT_CONTROLS(effects, custom_variation_drive_lookup, effects[41]);
                if (drive_row) {
                    drive_code = effects[44];
                    drive_level = effects[52];
                    drive_balance = effects[62];
                    drive_type = effects[41];
                    edit_drive = true;
                }
            }
        }
#endif
        const struct fmpm_drive_patch *drive = drive_row ? &factory_drive_patches[drive_row - 1] : NULL;
        fmpm_drive_active = drive != NULL;
        if (drive) {
            float direct = drive->dry, wet = drive->wet;
#if FMPM_CUSTOM_EFFECTS
            if (edit_drive)
                fmpm_edited_drive_mix(drive_balance, &direct, &wet);
            if (!fmpm_effect_capture && perf->preset.part[0x11] == 0)
                direct = 0.0f;
            if (edit_drive) {
                struct fmpm_meg_drive_config config = {.distortion = drive_type == 73};
                fmpm_meg_drive_parameters(drive_code, drive_level, &config.drive_gain, &config.output_gain);
                fmpm_insert_drive_init_meg(&fmpm_drive, drive->words, &config, direct, wet);
            } else
#endif
            if (drive->meg_profile)
                fmpm_insert_drive_init_meg(&fmpm_drive, drive->words,
                                          &factory_drive_meg[drive->meg_profile - 1], direct, wet);
            else
                fmpm_insert_drive_init(&fmpm_drive, drive->words, factory_drive_shape, direct, wet);
        }
#endif
#if FMPM_FACTORY_SOFTWARE_AMP
        unsigned amp_row = fmpm_effect_capture ? fmpm_effect_capture->amp : 0;
#if FMPM_CUSTOM_EFFECTS
        const uint8_t *amp_effects = perf->preset.effects;
        bool edit_amp = false;
        if (!fmpm_effect_capture) {
            amp_row = FMPM_FIND_EFFECT(amp_effects, custom_amp_lookup);
            if (!amp_row && amp_effects[41] == 75) {
                amp_row = FMPM_FIND_EFFECT_CONTROLS(amp_effects, custom_amp_lookup, 75);
                edit_amp = amp_row && factory_amp_patches[amp_row - 1].meg_profile;
                if (!edit_amp)
                    amp_row = 0;
            }
        }
#endif
        fmpm_amp_patch = amp_row ? &factory_amp_patches[amp_row - 1] : NULL;
        if (fmpm_amp_patch) {
            const struct fmpm_amp_patch *preset = fmpm_amp_patch;
            float direct = preset->dry, wet = preset->wet;
#if FMPM_CUSTOM_EFFECTS
            if (edit_amp && !preset->system)
                fmpm_edited_drive_mix(amp_effects[62], &direct, &wet);
            if (!preset->system && !fmpm_effect_capture && perf->preset.part[0x11] == 0)
                direct = 0.0f;
            if (edit_amp) {
                struct fmpm_meg_amp_config config = factory_amp_meg[preset->meg_profile - 1];
                fmpm_meg_drive_parameters(amp_effects[44], amp_effects[50], &config.drive_gain, &config.output_gain);
                fmpm_amp_init_meg(&fmpm_amp, preset->input, preset->words, &config, direct, wet);
            } else
#endif
            if (preset->meg_profile)
                fmpm_amp_init_meg(&fmpm_amp, preset->input, preset->words,
                                 &factory_amp_meg[preset->meg_profile - 1], direct, wet);
            else
                fmpm_amp_init(&fmpm_amp, preset->input, preset->words, factory_amp_shape, direct, wet);
        }
#endif
    }
#if FMPM_FACTORY_SOFTWARE_DRIVE
    if (fmpm_drive_active)
        fmpm_insert_drive_process(&fmpm_drive, frames, mono);
#endif
    if (fmpm_eq_active)
        fmpm_insert_eq_process(&fmpm_eq, frames, mono);
    if (fmpm_custom_variation_eq_active)
        fmpm_insert_eq_process(&fmpm_custom_variation_eq, frames, mono);
#if FMPM_FACTORY_SOFTWARE_AMP
    if (fmpm_amp_patch && !fmpm_amp_patch->system)
        fmpm_amp_process(&fmpm_amp, frames, mono);
#endif
}
#endif

static void fmpm_pan_gains(const struct fmpm_performance *perf, float gain[2])
{
    unsigned pan = perf->preset.part[0x0e] & 127;
    if (pan == 0)
        pan = perf->note_pan;
    gain[0] = factory_pan_gains[pan];
    gain[1] = factory_pan_gains[(128u - pan) & 127u];
}

static float fmpm_mixer_gain(unsigned code)
{
    if (code >= 255)
        return 0.0f;
    /* Every 16 attenuation steps halve a normal binary32 value. Adjust
     * its exponent to reproduce the full table with the same rounding. */
    union { float value; uint32_t bits; } gain = {.value = factory_mixer_fraction[code & 15]};
    gain.bits -= (uint32_t)(code >> 4) << 23;
    return gain.value;
}

#if FMPM_CUSTOM_EFFECTS
static unsigned fmpm_effect_code(unsigned level, unsigned pan)
{
    unsigned code = factory_effect_levels[level & 127] + custom_effect_pan[pan & 127];
    return code < 255 ? code : 255;
}

static unsigned fmpm_system_send_code(unsigned level)
{
    unsigned code = factory_effect_levels[level & 127] + 16u;
    return code < 255 ? code : 255;
}

static void fmpm_variation_returns(const struct fmpm_performance *perf, float *left, float *right)
{
    if (fmpm_effect_capture == NULL) {
        const uint8_t *effects = perf->preset.effects;
        *left = fmpm_mixer_gain(fmpm_effect_code(effects[63], effects[64]));
        *right = fmpm_mixer_gain(fmpm_effect_code(effects[63], 128u - effects[64]));
    }
}
#endif

static float fmpm_insert_fader(const struct fmpm_performance *perf)
{
    if (!fmpm_gain_after_insert(&perf->preset, 0))
        return 1.0f;
    unsigned code = factory_volume_codes[perf->preset.part[0x0b] & 127];
    if (perf->preset.element[0x0a] != 0)
        code += factory_volume_codes[perf->sources[EXPRESSION_CC] & 127];
    return fmpm_mixer_gain(code);
}

#if FMPM_FACTORY_MODULATION
#if FMPM_FACTORY_SYMPHONIC
static int fmpm_select_symphonic(unsigned row, struct fmpm_symphonic *state,
                                struct fmpm_symphonic_config *config, float *history)
{
    const struct fmpm_symphonic_patch *patch = &factory_symphonic_patches[row - SYMPHONIC_ROW_BASE];
    *config = factory_symphonic_template;
    config->increment[0] = patch->clock * 32u;
    config->increment[1] = patch->clock * 256u;
    const unsigned offsets[] = {0, 128, 64};
    for (unsigned i = 0; i < 3; ++i) {
        struct fmpm_symphonic_tap *tap = &config->taps[i];
        tap->offset = patch->offset + offsets[i];
        tap->rate = (float)patch->clock * 0x1p-18f;
        tap->feedback = 1.0f - (float)patch->clock * 0x1p-17f;
        tap->slow_depth = (float)(patch->slow_depth * 4u);
        tap->fast_depth = (float)(patch->fast_depth * 2u);
    }
    for (unsigned channel = 0; channel < 2; ++channel)
        memcpy(config->filter[channel], factory_symphonic_filters[patch->filter], sizeof(config->filter[0]));
    return fmpm_symphonic_reset(state, config, history, FACTORY_SYMPHONIC_HISTORY);
}
#endif

static void fmpm_select_modulation(void)
{
    fmpm_modulation_dirty = false;
    fmpm_modulation_fed = false;
    fmpm_modulation_patch = NULL;
    fmpm_variation_patch = NULL;
    const struct fmpm_modulation_patch *preset = fmpm_effect_capture ? &fmpm_effect_capture->modulation : NULL;
#if FMPM_CUSTOM_EFFECTS
    const struct fmpm_performance *perf = &fmpm_voice.performance;
    if (fmpm_effect_capture == NULL) {
        static struct fmpm_modulation_patch custom;
        const uint8_t *effects = perf->preset.effects;
        custom = (struct fmpm_modulation_patch){
            .chorus = FMPM_FIND_EFFECT(effects, custom_chorus_lookup),
            .phaser = FMPM_FIND_EFFECT(effects, custom_phaser_lookup),
            .variation = FMPM_FIND_EFFECT(effects, custom_modulation_variation_lookup),
        };
#if FMPM_FACTORY_SYMPHONIC
        if (effects[20] == 68)
            custom.chorus = FMPM_FIND_EFFECT(effects, custom_symphonic_lookup);
#endif
        preset = &custom;
    }
#endif
    if (!preset)
        return;
    if (preset->variation) {
        const struct fmpm_modulation_variation *variation = &factory_modulation_variations[preset->variation - 1];
        /* Each patch has one Variation algorithm. A modulation Variation
         * can reuse the delay region immediately after the packed reverb. */
#if FMPM_FACTORY_DELAY
        _Static_assert(EFFECT_POOL_SAMPLES >= FMPM_REVERB_SAMPLES + FACTORY_VARIATION_HISTORY,
                       "Shared Variation history");
        float *history = fmpm_effect_history + fmpm_reverb_history_samples;
#else
        float *history = fmpm_variation_history;
#endif
#if FMPM_FACTORY_VARIATION_SYMPHONIC
        if (variation->row >= SYMPHONIC_ROW_BASE) {
            _Static_assert(FACTORY_VARIATION_HISTORY >= FACTORY_SYMPHONIC_HISTORY, "Shared Variation block history");
            memset(fmpm_variation_mid_state, 0, sizeof(fmpm_variation_mid_state));
            if (fmpm_select_symphonic(variation->row, &fmpm_variation.symphonic,
                                     &fmpm_variation_symphonic_config, history) == 0)
                fmpm_variation_patch = variation;
        } else
#endif
        if (fmpm_chorus_reset(&fmpm_variation.chorus, &factory_chorus_configs[variation->row - 1],
                              history, FACTORY_VARIATION_HISTORY) == 0)
            fmpm_variation_patch = variation;
    }
#if FMPM_FACTORY_SYMPHONIC
    if (preset->chorus >= SYMPHONIC_ROW_BASE) {
        _Static_assert(FACTORY_CHORUS_HISTORY >= FACTORY_SYMPHONIC_HISTORY, "Shared Chorus block history");
        if (fmpm_select_symphonic(preset->chorus, &fmpm_chorus_block.symphonic,
                                 &fmpm_symphonic_config, fmpm_chorus_history) != 0)
            return;
    } else
#endif
    if (preset->chorus) {
        if (fmpm_chorus_reset(&fmpm_chorus_block.chorus, &factory_chorus_configs[preset->chorus - 1],
                              fmpm_chorus_history, FACTORY_CHORUS_HISTORY) != 0)
            return;
#if FMPM_CUSTOM_EFFECTS
        if (fmpm_effect_capture == NULL)
            fmpm_chorus_block.chorus.config.phase_increment = perf->preset.effects[22] * 32u;
#endif
    } else if (preset->phaser) {
        memset(&fmpm_chorus_block.phaser, 0, sizeof(fmpm_chorus_block.phaser));
    } else {
        return;
    }
    fmpm_modulation_patch = preset;
}

/* Feed the Chorus block from the part's mono send and the stereo Variation bus.
 * Keep processing a fed instance when its input send drops so its tail can decay. */
static bool fmpm_render_modulation(const struct fmpm_performance *perf, const float *mono,
                                   const float *variation, const float *cross, float fader,
                                   float *wet, unsigned frames)
{
    const struct fmpm_modulation_patch *preset = fmpm_modulation_patch;
    if (!preset)
        return false;
    float part_send = fmpm_gain_after_insert(&perf->preset, 0) ? 0.0f :
        (float)factory_send_gains[perf->preset.part[0x12] & 127][0] * (0.5f / 32768.0f) * fader;
    float right_send = part_send;
#if FMPM_CUSTOM_EFFECTS && FMPM_FACTORY_EQ
    bool mono_variation = fmpm_custom_variation_eq_active;
#if FMPM_FACTORY_SOFTWARE_AMP
    mono_variation |= fmpm_amp_patch && !fmpm_amp_patch->system && fmpm_effect_capture == NULL;
#endif
    if (mono_variation) {
        float pan[2];
        fmpm_pan_gains(perf, pan);
        part_send = 0.0f;
        right_send = 0.5f * fader * pan[1] * fmpm_mixer_gain(factory_effect_levels[perf->preset.part[0x12] & 127]);
    }
#endif
    float route_left = cross ? cross[0] : 0.0f;
    float route_right = cross ? cross[1] : 0.0f;
    fmpm_modulation_fed |= part_send != 0 || right_send != 0 || route_left != 0 || route_right != 0;
    if (!fmpm_modulation_fed)
        return false;
    if (route_left != 0 || route_right != 0) {
        for (unsigned i = 0; i < frames; ++i) {
            wet[2 * i] = mono[i] * part_send + variation[2 * i] * route_left;
            wet[2 * i + 1] = mono[i] * right_send + variation[2 * i + 1] * route_right;
        }
    } else {
        for (unsigned i = 0; i < frames; ++i) {
            wet[2 * i] = mono[i] * part_send;
            wet[2 * i + 1] = mono[i] * right_send;
        }
    }
#if FMPM_FACTORY_SYMPHONIC
    if (preset->chorus >= SYMPHONIC_ROW_BASE) {
        if (fmpm_symphonic_process(&fmpm_chorus_block.symphonic, frames, wet) != 0) {
            fmpm_modulation_patch = NULL;
            return false;
        }
    } else
#endif
    if (preset->chorus)
        fmpm_chorus_process(&fmpm_chorus_block.chorus, frames, wet);
    else
        fmpm_phaser_process(&fmpm_chorus_block.phaser, &factory_phaser_configs[preset->phaser - 1], frames, wet);
    return true;
}

static void fmpm_add_modulation(const float *wet, float *stereo, float *reverb_input, unsigned frames)
{
    const struct fmpm_modulation_patch *preset = fmpm_modulation_patch;
    unsigned left_code = preset->returns[0], right_code = preset->returns[1], reverb_code = preset->to_reverb;
#if FMPM_CUSTOM_EFFECTS
    if (fmpm_effect_capture == NULL) {
        const uint8_t *effects = fmpm_voice.performance.preset.effects;
        left_code = fmpm_effect_code(effects[32], effects[33]);
        right_code = fmpm_effect_code(effects[32], 128u - effects[33]);
        reverb_code = fmpm_system_send_code(effects[34]);
    }
#endif
    float left = fmpm_mixer_gain(left_code);
    float right = fmpm_mixer_gain(right_code);
    float reverb = 1.4142135623730951f * fmpm_mixer_gain(reverb_code);
    for (unsigned i = 0; i < frames; ++i) {
        reverb_input[i] += (wet[2 * i] + wet[2 * i + 1]) * reverb;
        stereo[2 * i] += wet[2 * i] * left;
        stereo[2 * i + 1] += wet[2 * i + 1] * right;
    }
}

static bool fmpm_mix_modulation_variation(const struct fmpm_performance *perf, const float *mono,
                                         float *stereo, unsigned frames, float dry, float send,
                                         const float pan[2], float fader)
{
    const struct fmpm_modulation_variation *preset = fmpm_variation_patch;
    float effect[128], wet[128], reverb_input[64];
#if FMPM_FACTORY_VARIATION_SYMPHONIC
    bool symphonic = preset->row >= SYMPHONIC_ROW_BASE;
    if (symphonic) {
        if (preset->mid_eq) {
            const float *mid = factory_variation_mid[preset->mid_eq - 1];
            float *state = fmpm_variation_mid_state;
            for (unsigned i = 0; i < frames; ++i) {
                float sample = mono[i];
                float filtered = mid[0] * sample + state[0];
                state[0] = mid[1] * sample + mid[3] * filtered + state[1];
                state[1] = mid[2] * sample + mid[4] * filtered;
                effect[2 * i] = effect[2 * i + 1] = filtered;
            }
        } else {
            for (unsigned i = 0; i < frames; ++i)
                effect[2 * i] = effect[2 * i + 1] = mono[i];
        }
        if (fmpm_symphonic_process(&fmpm_variation.symphonic, frames, effect) != 0) {
            fmpm_variation_patch = NULL;
            return false;
        }
    } else
#endif
    {
        float input = preset->system ?
            (float)factory_send_gains[perf->preset.part[0x14] & 127][0] * (0.5f / 32768.0f) * fader : 0.5f;
        float in_left = preset->system ? input * pan[0] * 1.4142135623730951f : input;
        float in_right = preset->system ? input * pan[1] * 1.4142135623730951f : input;
        for (unsigned i = 0; i < frames; ++i) {
            effect[2 * i] = mono[i] * in_left;
            effect[2 * i + 1] = mono[i] * in_right;
        }
        fmpm_chorus_process(&fmpm_variation.chorus, frames, effect);
    }
    if (preset->system) {
        float left = fmpm_mixer_gain(preset->returns[0]), right = fmpm_mixer_gain(preset->returns[1]);
#if FMPM_CUSTOM_EFFECTS
        fmpm_variation_returns(perf, &left, &right);
#endif
        unsigned reverb_code = preset->to_reverb, chorus_code = preset->to_chorus;
#if FMPM_CUSTOM_EFFECTS
        if (fmpm_effect_capture == NULL) {
            reverb_code = fmpm_system_send_code(perf->preset.effects[65]);
            chorus_code = fmpm_system_send_code(perf->preset.effects[66]);
        }
#endif
        float reverb = 1.4142135623730951f * fmpm_mixer_gain(reverb_code);
        float gain = fmpm_mixer_gain(chorus_code);
        const float cross[2] = {gain, gain};
        bool have_modulation = fmpm_render_modulation(perf, mono, effect, cross, fader, wet, frames);
        for (unsigned i = 0; i < frames; ++i) {
            reverb_input[i] = mono[i] * send + (effect[2 * i] + effect[2 * i + 1]) * reverb;
            effect[2 * i] = mono[i] * (dry * pan[0]) + effect[2 * i] * left;
            effect[2 * i + 1] = mono[i] * (dry * pan[1]) + effect[2 * i + 1] * right;
        }
        if (have_modulation)
            fmpm_add_modulation(wet, effect, reverb_input, frames);
    }
#if FMPM_FACTORY_VARIATION_SYMPHONIC
    else if (symphonic) {
        float clean = dry * fmpm_mixer_gain(preset->gain[0]);
        float processed = dry * fmpm_mixer_gain(preset->gain[1]);
        float reverb = fader * (1.4142135623730951f * fmpm_mixer_gain(preset->to_reverb));
        float gain = fmpm_mixer_gain(preset->to_chorus);
        const float cross[2] = {gain, gain};
        bool have_modulation = fmpm_render_modulation(perf, mono, effect, cross, fader, wet, frames);
        for (unsigned i = 0; i < frames; ++i) {
            float left = effect[2 * i], right = effect[2 * i + 1];
            reverb_input[i] = (left + right) * reverb;
            effect[2 * i] = mono[i] * (clean * pan[0]) + left * processed;
            effect[2 * i + 1] = mono[i] * (clean * pan[1]) + right * processed;
        }
        if (have_modulation)
            fmpm_add_modulation(wet, effect, reverb_input, frames);
    }
#endif
    else {
        float clean = fmpm_mixer_gain(preset->gain[0]), processed = fmpm_mixer_gain(preset->gain[1]);
        for (unsigned i = 0; i < frames; ++i) {
            float left = mono[i] * (clean * pan[0]) + effect[2 * i] * processed;
            float right = mono[i] * (clean * pan[1]) + effect[2 * i + 1] * processed;
            reverb_input[i] = (left + right) * (0.5f * send);
            effect[2 * i] = left * dry;
            effect[2 * i + 1] = right * dry;
        }
    }
    if (fmpm_reverb_active) {
        PLAT_FAR(fmpm_reverb_process)(&fmpm_reverb, frames, reverb_input, stereo);
        for (unsigned i = 0; i < 2 * frames; ++i)
            stereo[i] += effect[i];
    } else {
        memcpy(stereo, effect, 2 * frames * sizeof(float));
    }
    return true;
}
#endif

#if FMPM_FACTORY_DELAY
#if FMPM_CUSTOM_EFFECTS
#include "delay_parameters.inc"
#endif

static bool fmpm_select_delay(void)
{
    fmpm_delay_dirty = false;
    fmpm_delay_patch = NULL;
    unsigned row = fmpm_effect_capture ? fmpm_effect_capture->delay : 0;
#if FMPM_CUSTOM_EFFECTS
    const uint8_t *effects = fmpm_voice.performance.preset.effects;
    if (!fmpm_effect_capture)
        row = FMPM_FIND_EFFECT(effects, custom_delay_lookup);
    bool edited = false;
    if (!row && !fmpm_effect_capture) {
#if FMPM_FACTORY_COMPRESSOR
        if (effects[41] == 83 && effects[44] <= 19 && effects[46] <= 67 &&
            effects[48] >= 79 && effects[48] <= 121 &&
            (effects[50] == 2 || effects[50] == 4 || effects[50] == 6) && effects[52] <= 127)
            edited = true;
#endif
#if FMPM_FACTORY_AURAL_EXCITER
        if (effects[41] == 81 && effects[46] <= 127 && effects[48] <= 127)
            edited = true;
#endif
#if FMPM_FACTORY_TREMOLO
        if (effects[41] == 70 && effects[44] <= 127)
            edited = true;
#endif
        if (edited)
            row = FMPM_FIND_EDITED_VARIATION(effects);
    }
#endif
    if (!row) {
#if FMPM_CUSTOM_EFFECTS
        if (!fmpm_effect_capture)
            return fmpm_select_parameter_delay(effects, DEMO_EFFECT_CAPACITY);
#endif
        return true;
    }
    const struct fmpm_delay_patch *preset = &factory_delay_patches[row - 1];
    for (unsigned gain = 0; gain < DELAY_GAIN_COUNT; ++gain)
        for (unsigned side = 0; side < 2; ++side) {
            unsigned code = preset->gains[gain][side];
            float scale = 1.0f;
            /* Reverb uses sqrt(2) times the attenuation, an exact 8-step shift. */
            if (gain == DELAY_TO_REVERB && code != 255) {
                if (code < 8) {
                    code += 16;
                    scale = 2.0f;
                }
                code -= 8;
            }
            fmpm_delay_gains[gain][side] = scale * fmpm_mixer_gain(code);
        }
#if FMPM_FACTORY_AURAL_EXCITER
    if (preset->exciter) {
        fmpm_variation_state.exciter = (struct fmpm_exciter){0};
        fmpm_exciter_config = &factory_exciter[preset->exciter - 1];
#if FMPM_CUSTOM_EFFECTS
        if (edited) {
            fmpm_edited_exciter = *fmpm_exciter_config;
            fmpm_exciter_controls(&fmpm_edited_exciter, effects[46], effects[48]);
            fmpm_exciter_config = &fmpm_edited_exciter;
        }
#endif
        fmpm_delay_patch = preset;
        return true;
    }
#endif
#if FMPM_FACTORY_COMPRESSOR
    if (preset->compressor) {
#if FMPM_FACTORY_COMPRESSOR_SYSTEM
        if (preset->system && !fmpm_eq_active)
            return true;
#endif
        fmpm_variation_state.compressor = (struct fmpm_compressor){0};
        fmpm_compressor_config = &factory_compressor[preset->compressor - 1];
#if FMPM_CUSTOM_EFFECTS
        if (edited) {
            fmpm_edited_compressor = *fmpm_compressor_config;
            fmpm_compressor_controls(&fmpm_edited_compressor, effects[44], effects[48], effects[52]);
            fmpm_compressor_release_ratio(&fmpm_edited_compressor, effects[46], effects[50]);
            fmpm_compressor_config = &fmpm_edited_compressor;
        }
#endif
        fmpm_delay_patch = preset;
        return true;
    }
#endif
#if FMPM_FACTORY_TOUCH_WAH
    if (preset->touch_wah) {
#if FMPM_FACTORY_TOUCH_WAH_SYSTEM
        if (preset->system && !fmpm_drive_active)
            return true;
#endif
        fmpm_variation_state.touch_wah = (struct fmpm_touch_wah){0};
        fmpm_delay_patch = preset;
        return true;
    }
#endif
    const float *dry = fmpm_delay_gains[DELAY_DRY], *wet = fmpm_delay_gains[DELAY_WET];
    /* Reverb takes only its active histories at the start of the pool. */
    unsigned reverb_samples = fmpm_reverb_history_samples;
    float *history = fmpm_effect_history + reverb_samples;
    unsigned capacity = DEMO_EFFECT_CAPACITY - reverb_samples;
#if FMPM_FACTORY_ROOM3
    if (preset->room3) {
        if (fmpm_room3_reset(&fmpm_variation_state.room3, &factory_room3, history, capacity))
            fmpm_delay_patch = preset;
        return fmpm_delay_patch != NULL;
    }
#endif
#if FMPM_FACTORY_TREMOLO
    if (preset->tremolo) {
        if (capacity >= FMPM_TREMOLO_HISTORY) {
            fmpm_tremolo_reset(&fmpm_variation_state.tremolo, history);
            fmpm_tremolo_config = &factory_tremolo;
#if FMPM_CUSTOM_EFFECTS
            if (edited) {
                fmpm_edited_tremolo = factory_tremolo;
                fmpm_tremolo_rate(&fmpm_edited_tremolo, effects[44]);
                fmpm_tremolo_config = &fmpm_edited_tremolo;
            }
#endif
            fmpm_delay_patch = preset;
        }
        return fmpm_delay_patch != NULL;
    }
#endif
#if FMPM_FACTORY_ROTARY
    if (preset->rotary) {
        if (capacity >= FMPM_ROTARY_HISTORY) {
            fmpm_rotary_reset(&fmpm_variation_state.rotary, history);
            fmpm_delay_patch = preset;
        }
        return fmpm_delay_patch != NULL;
    }
#endif
#if FMPM_FACTORY_PITCH_CHANGE
    if (preset->pitch) {
        const struct fmpm_pitch_config *config = &factory_pitch_change[preset->pitch - 1];
        if (fmpm_pitch_change_reset(&fmpm_variation_state.pitch_change, config, history, capacity) == 0)
            fmpm_delay_patch = preset;
        return fmpm_delay_patch != NULL;
    }
#endif
#if FMPM_FACTORY_EARLY_REF
    if (preset->early_ref) {
        static struct fmpm_early_ref_config config;
        unsigned row = preset->early_ref - 1;
        memcpy(config.lengths, factory_early_ref_configs[row].lengths, sizeof config.lengths);
        memcpy(config.ages, factory_early_ref_configs[row].ages, sizeof config.ages);
        float coefficients[40];
        for (unsigned i = 0; i < sizeof coefficients / sizeof coefficients[0]; ++i)
            coefficients[i] = factory_early_ref_configs[row].coefficients[i] * 0x1p-9f;
        memcpy(config.input_filter, coefficients, sizeof config.input_filter);
        memcpy(config.diffusion, coefficients + 6, sizeof config.diffusion);
        memcpy(config.pickups, coefficients + 22, sizeof config.pickups);
        memcpy(config.pickup_feedback, coefficients + 36, sizeof config.pickup_feedback);
#if FMPM_FACTORY_REFLECTION_RETURN
        const float mute[2] = {0, 0}, unity[2] = {1, 1};
        if (preset->reflection_return) {
            dry = mute;
            wet = unity;
        }
#endif
        if (fmpm_early_ref_reset(&fmpm_variation_state.early_ref, &config, dry, wet, history, capacity) == 0)
            fmpm_delay_patch = preset;
        return fmpm_delay_patch != NULL;
    }
#endif
#if FMPM_FACTORY_STEREO_DELAY
    if (preset->stereo) {
        const struct fmpm_stereo_delay_patch *packed = &factory_stereo_delay_configs[preset->stereo - 1];
        bool echo = packed->echo;
        float damping = packed->damping * 0x1p-9f;
        fmpm_stereo_config = (struct fmpm_delay_stereo_config){
            .write_offset = {echo ? 1 : 16384, echo ? 16384 : 1},
            .right_input = {!echo, echo},
        };
        for (unsigned i = 0; i < 4; ++i)
            fmpm_stereo_config.read_offset[i] = packed->read_offset[i];
        for (unsigned side = 0; side < 2; ++side) {
            memcpy(fmpm_stereo_config.input_filter[side], factory_stereo_delay_filter,
                   sizeof(factory_stereo_delay_filter));
            fmpm_stereo_config.damping[side][0] = damping;
            fmpm_stereo_config.damping[side][1] = 1.0f - damping;
            fmpm_stereo_config.feedback[side][side ^ !echo] = packed->feedback[side] * 0x1p-9f;
            fmpm_stereo_config.direct[side][side] = echo ? 0.0f : dry[side];
            fmpm_stereo_config.taps[side][0] = echo ? 1.0f : 0.5f * wet[side];
            fmpm_stereo_config.taps[side][side + 1] = packed->secondary * 0x1p-9f;
        }
        if (fmpm_delay_stereo_reset(&fmpm_variation_state.stereo_delay, &fmpm_stereo_config, history, capacity) == 0)
            fmpm_delay_patch = preset;
        return fmpm_delay_patch != NULL;
    }
#endif
    struct fmpm_delay_lr_config config = {
        .feedback_age = {preset->ages[0], preset->ages[1]},
        .output_age = {preset->ages[2], preset->ages[3]},
        .input_right = 1.0f,
        .direct = {{dry[0], 0}, {0, dry[1]}},
        .taps = {{0, wet[0], 0}, {0, 0, wet[1]}},
    };
    uint16_t words[FMPM_DELAY_LR_NATIVE_WORDS] = {0};
    for (unsigned i = 0; i < sizeof(factory_delay_word_slots); ++i)
        words[factory_delay_word_slots[i]] = preset->words[i];
#if FMPM_FACTORY_DELAY_LCR
    if (preset->center_tap)
        fmpm_delay_lcr_native_filters(&config, words, wet);
    else
#endif
        fmpm_delay_lr_native_filters(&config, words);
    if (fmpm_delay_lr_reset_split(&fmpm_variation_state.delay, &config, history, capacity,
                                  fmpm_delay_tail, EFFECT_TAIL_SAMPLES) == 0)
        fmpm_delay_patch = preset;
    return fmpm_delay_patch != NULL;
}

static void fmpm_mix_delay(const struct fmpm_performance *perf, const float *mono,
                           float *stereo, unsigned frames, float dry, float send, const float pan[2], float fader)
{
    const struct fmpm_delay_patch *preset = fmpm_delay_patch;
    float effect[128], reverb_input[64];
#if FMPM_FACTORY_ECHO || FMPM_FACTORY_PITCH_CHANGE || FMPM_FACTORY_AURAL_EXCITER || FMPM_FACTORY_COMPRESSOR || FMPM_FACTORY_ROTARY || FMPM_FACTORY_REFLECTION_RETURN || FMPM_FACTORY_TREMOLO
    bool wet_insert_return = false;
#if FMPM_FACTORY_PITCH_CHANGE
    wet_insert_return |= preset->pitch != 0;
#endif
#if FMPM_FACTORY_AURAL_EXCITER
    wet_insert_return |= preset->exciter != 0;
#endif
#if FMPM_FACTORY_COMPRESSOR
    wet_insert_return |= preset->compressor != 0;
#endif
#if FMPM_FACTORY_ROTARY
    wet_insert_return |= preset->rotary != 0;
#endif
#if FMPM_FACTORY_TREMOLO
    wet_insert_return |= preset->tremolo;
#endif
#if FMPM_FACTORY_REFLECTION_RETURN
    wet_insert_return |= preset->reflection_return;
#endif
#if FMPM_FACTORY_ECHO
    wet_insert_return |= preset->stereo && fmpm_stereo_config.write_offset[0] == 1;
#endif
#endif
#if FMPM_FACTORY_TOUCH_WAH_SYSTEM || FMPM_FACTORY_COMPRESSOR_SYSTEM
    bool post_mono_send = false;
#if FMPM_FACTORY_TOUCH_WAH_SYSTEM
    post_mono_send |= preset->touch_wah != 0;
#endif
#if FMPM_FACTORY_COMPRESSOR_SYSTEM
    post_mono_send |= preset->compressor != 0;
#endif
    if (post_mono_send && preset->system) {
        /* These sends use the mono insert output before part pan. The
         * stereo output buffer is scratch space until the final mix. */
        unsigned code = factory_effect_levels[perf->preset.part[0x14] & 127] + FMPM_POST_MONO_SEND_PAD;
        float gain = fmpm_mixer_gain(code) * fader;
        for (unsigned i = 0; i < frames; ++i)
            stereo[i] = mono[i] * gain;
    } else
#endif
    if (preset->system) {
        float pre_gain = (float)factory_send_gains[perf->preset.part[0x14] & 127][1] * (2.8284271247461903f / 32768.0f);
        pre_gain *= fader;
        float left = pre_gain * pan[0], right = pre_gain * pan[1];
#if FMPM_FACTORY_STEREO_DELAY
        if (preset->stereo && perf->preset.effects[92] == 0 && stereo_delay_post_insert_pan != 0)
            left = right = pre_gain * stereo_delay_post_insert_pan;
#endif
        for (unsigned i = 0; i < frames; ++i) {
            effect[2 * i] = mono[i] * left;
            effect[2 * i + 1] = mono[i] * right;
        }
    } else {
        for (unsigned i = 0; i < frames; ++i)
            effect[2 * i] = effect[2 * i + 1] = mono[i];
    }
#if FMPM_FACTORY_TOUCH_WAH
    if (preset->touch_wah)
        fmpm_touch_wah_process(&fmpm_variation_state.touch_wah, &factory_touch_wah[preset->touch_wah - 1],
                               frames, preset->system ? stereo : mono, effect);
    else
#endif
#if FMPM_FACTORY_AURAL_EXCITER
    if (preset->exciter)
        fmpm_exciter_process(&fmpm_variation_state.exciter, fmpm_exciter_config, frames, mono, effect);
    else
#endif
#if FMPM_FACTORY_COMPRESSOR
    if (preset->compressor)
        fmpm_compressor_process(&fmpm_variation_state.compressor, fmpm_compressor_config,
                                frames, preset->system ? stereo : mono, effect);
    else
#endif
#if FMPM_FACTORY_ROTARY
    if (preset->rotary)
        fmpm_rotary_process(&fmpm_variation_state.rotary, &factory_rotary[preset->rotary - 1], frames, mono, effect);
    else
#endif
#if FMPM_FACTORY_TREMOLO
    if (preset->tremolo)
        fmpm_tremolo_process(&fmpm_variation_state.tremolo, fmpm_tremolo_config, frames, mono, effect);
    else
#endif
#if FMPM_FACTORY_ROOM3
    if (preset->room3)
        fmpm_room3_process(&fmpm_variation_state.room3, &factory_room3, frames, effect);
    else
#endif
#if FMPM_FACTORY_PITCH_CHANGE
    if (preset->pitch)
        fmpm_pitch_change_process(&fmpm_variation_state.pitch_change, frames, effect);
    else
#endif
#if FMPM_FACTORY_EARLY_REF
    if (preset->early_ref)
        PLAT_FAR(fmpm_early_ref_process)(&fmpm_variation_state.early_ref, frames, effect);
    else
#endif
#if FMPM_FACTORY_STEREO_DELAY
    if (preset->stereo)
        PLAT_FAR(fmpm_delay_stereo_process)(&fmpm_variation_state.stereo_delay, frames, effect);
    else
#endif
        fmpm_delay_lr_process(&fmpm_variation_state.delay, frames, effect);
#if FMPM_FACTORY_MODULATION
    float modulation[128];
    bool has_cross_send = preset->system;
#if FMPM_FACTORY_PITCH_CHANGE
    has_cross_send |= preset->pitch != 0;
#endif
#if FMPM_FACTORY_AURAL_EXCITER
    has_cross_send |= preset->exciter != 0;
#endif
    const float *cross_send = has_cross_send ? fmpm_delay_gains[DELAY_TO_CHORUS] : NULL;
#if FMPM_CUSTOM_EFFECTS
    float system_chorus[2];
    if (preset->system && fmpm_effect_capture == NULL) {
        system_chorus[0] = system_chorus[1] = fmpm_mixer_gain(fmpm_system_send_code(perf->preset.effects[66]));
        cross_send = system_chorus;
    }
#endif
#if FMPM_FACTORY_TOUCH_WAH
    float wah_send[2];
    if (preset->touch_wah && !preset->system) {
        /* The insert's mixed mono output feeds both part sends before pan. */
        float clean = fmpm_delay_gains[DELAY_DRY][0];
        float wet = fmpm_delay_gains[DELAY_WET][0];
        for (unsigned i = 0; i < frames; ++i)
            effect[2 * i] = effect[2 * i + 1] = mono[i] * clean + effect[2 * i] * wet;
        float chorus = (float)factory_send_gains[perf->preset.part[0x12] & 127][0] * (0.5f / 32768.0f);
        wah_send[0] = wah_send[1] = chorus * fader;
        cross_send = wah_send;
    }
#endif
    bool have_modulation = fmpm_render_modulation(perf, mono, effect, cross_send, fader, modulation, frames);
#endif

#if FMPM_FACTORY_TOUCH_WAH
    if (preset->touch_wah && !preset->system) {
        float left = dry * pan[0], right = dry * pan[1];
        for (unsigned i = 0; i < frames; ++i) {
            float sample = effect[2 * i];
            reverb_input[i] = sample * send;
            effect[2 * i] = sample * left;
            effect[2 * i + 1] = sample * right;
        }
    } else
#endif
    if (preset->system) {
        float left = dry * pan[0], right = dry * pan[1];
        float wet_left = fmpm_delay_gains[DELAY_RETURN][0], wet_right = fmpm_delay_gains[DELAY_RETURN][1];
#if FMPM_CUSTOM_EFFECTS
        fmpm_variation_returns(perf, &wet_left, &wet_right);
#endif
        const float *to_reverb = fmpm_delay_gains[DELAY_TO_REVERB];
#if FMPM_CUSTOM_EFFECTS
        float system_reverb[2];
        if (fmpm_effect_capture == NULL) {
            unsigned code = fmpm_system_send_code(perf->preset.effects[65]);
            system_reverb[0] = system_reverb[1] = fmpm_mixer_gain(code == 255 ? code : code - 8u);
            to_reverb = system_reverb;
        }
#endif
        for (unsigned i = 0; i < frames; ++i) {
            reverb_input[i] = mono[i] * send + (effect[2 * i] * to_reverb[0] +
                                               effect[2 * i + 1] * to_reverb[1]);
            effect[2 * i] = effect[2 * i] * wet_left + mono[i] * left;
            effect[2 * i + 1] = effect[2 * i + 1] * wet_right + mono[i] * right;
        }
    }
#if FMPM_FACTORY_ECHO || FMPM_FACTORY_PITCH_CHANGE || FMPM_FACTORY_AURAL_EXCITER || FMPM_FACTORY_COMPRESSOR || FMPM_FACTORY_ROTARY || FMPM_FACTORY_REFLECTION_RETURN || FMPM_FACTORY_TREMOLO
    else if (wet_insert_return) {
        /* These inserts feed reverb from the wet return independently of CC91. */
        float direct_left = dry * pan[0] * fmpm_delay_gains[DELAY_DRY][0];
        float direct_right = dry * pan[1] * fmpm_delay_gains[DELAY_DRY][1];
        float wet_left = dry * fmpm_delay_gains[DELAY_WET][0];
        float wet_right = dry * fmpm_delay_gains[DELAY_WET][1];
        float reverb_left = fader * fmpm_delay_gains[DELAY_TO_REVERB][0];
        float reverb_right = fader * fmpm_delay_gains[DELAY_TO_REVERB][1];
        for (unsigned i = 0; i < frames; ++i) {
            reverb_input[i] = effect[2 * i] * reverb_left + effect[2 * i + 1] * reverb_right;
            effect[2 * i] = mono[i] * direct_left + effect[2 * i] * wet_left;
            effect[2 * i + 1] = mono[i] * direct_right + effect[2 * i + 1] * wet_right;
        }
    }
#endif
    else {
        for (unsigned i = 0; i < frames; ++i) {
            reverb_input[i] = (effect[2 * i] + effect[2 * i + 1]) * (0.5f * send);
            effect[2 * i] *= dry;
            effect[2 * i + 1] *= dry;
        }
    }
#if FMPM_FACTORY_MODULATION
    if (have_modulation)
        fmpm_add_modulation(modulation, effect, reverb_input, frames);
#endif
    if (fmpm_reverb_active) {
        PLAT_FAR(fmpm_reverb_process)(&fmpm_reverb, frames, reverb_input, stereo);
        for (unsigned i = 0; i < 2 * frames; ++i)
            stereo[i] += effect[i];
    } else {
        memcpy(stereo, effect, 2 * frames * sizeof(float));
    }
}
#endif

#if FMPM_FACTORY_REVERB && FMPM_CUSTOM_EFFECTS && FMPM_FACTORY_EQ
static bool fmpm_amp_system_profile(void)
{
#if FMPM_FACTORY_SOFTWARE_AMP
    return fmpm_amp_patch && fmpm_amp_patch->system && fmpm_effect_capture == NULL;
#else
    return false;
#endif
}

static void fmpm_mix_custom_variation(const struct fmpm_performance *perf, const float *mono,
                                       float *stereo, unsigned frames, float dry, float send,
                                       const float pan[2], float fader, bool amp)
{
    const uint8_t *effects = perf->preset.effects, *part = perf->preset.part;
    bool system = effects[67] == 1;
    float effect[128], wet[128], reverb_input[64];
#if FMPM_FACTORY_SOFTWARE_AMP
    if (amp) {
        float input_gain = fmpm_amp_patch->post_insert_send_gain;
        if (input_gain == 0.0f)
            input_gain = 0.5f * (pan[0] + pan[1]);
        float input = (float)factory_send_gains[part[0x14] & 127][0] * (1.0f / 32768.0f);
        float gain = (input * input_gain) * fader;
        for (unsigned i = 0; i < frames; ++i)
            wet[i] = mono[i] * gain;
        fmpm_amp_process(&fmpm_amp, frames, wet);
        for (unsigned i = 0; i < frames; ++i)
            effect[2 * i] = effect[2 * i + 1] = wet[i];
    } else
#endif
    {
        float input = system ? fmpm_mixer_gain(factory_effect_levels[part[0x14] & 127]) * fader : 1.0f;
        for (unsigned i = 0; i < frames; ++i) {
            effect[2 * i] = mono[i] * (input * pan[0]);
            effect[2 * i + 1] = mono[i] * (input * pan[1]);
        }
        fmpm_insert_eq_process_stereo(fmpm_stereo_eq, frames, effect);
    }
    float left = dry, right = dry, reverb, chorus;
    if (system) {
        fmpm_variation_returns(perf, &left, &right);
        reverb = 1.4142135623730951f * fmpm_mixer_gain(fmpm_system_send_code(effects[65]));
        chorus = fmpm_mixer_gain(fmpm_system_send_code(effects[66]));
    } else {
        /* H8 sends the panned stereo insert output to both system blocks. */
        reverb = 0.7071067811865475f * send;
        chorus = 0.5f * fader * fmpm_mixer_gain(factory_effect_levels[part[0x12] & 127]);
    }
#if FMPM_FACTORY_MODULATION
    const float cross[2] = {chorus, chorus};
    bool have_modulation = fmpm_render_modulation(perf, mono, effect, cross, fader, wet, frames);
#endif
    for (unsigned i = 0; i < frames; ++i) {
        reverb_input[i] = (effect[2 * i] + effect[2 * i + 1]) * reverb;
        stereo[2 * i] = effect[2 * i] * left;
        stereo[2 * i + 1] = effect[2 * i + 1] * right;
        if (system) {
            reverb_input[i] += mono[i] * send;
            stereo[2 * i] += mono[i] * (dry * pan[0]);
            stereo[2 * i + 1] += mono[i] * (dry * pan[1]);
        }
    }
#if FMPM_FACTORY_MODULATION
    if (have_modulation)
        fmpm_add_modulation(wet, stereo, reverb_input, frames);
#endif
    if (fmpm_reverb_active) {
        PLAT_FAR(fmpm_reverb_process)(&fmpm_reverb, frames, reverb_input, wet);
        for (unsigned i = 0; i < 2 * frames; ++i)
            stereo[i] += wet[i];
    }
}
#endif

#if FMPM_FACTORY_REVERB
/* Mix the direct bus and reverb bus from the recovered send
 * matrix. The prototype uses normalized float samples at the bus inputs. */
void fmpm_mix_reverb(const float *mono, float *stereo, unsigned frames)
{
    const struct fmpm_performance *perf = &fmpm_voice.performance;
    fmpm_resolve_effects(perf->preset.effects);
    if (fmpm_reverb_dirty) {
        fmpm_reverb_dirty = false;
        unsigned row = fmpm_effect_capture ? fmpm_effect_capture->reverb : 0;
#if FMPM_CUSTOM_EFFECTS
        bool use_profile = fmpm_effect_capture == NULL;
        if (use_profile)
            row = FMPM_FIND_EFFECT(perf->preset.effects, custom_reverb_lookup);
#endif
#if FMPM_COMPACT_REVERB_RECORDS
        uint8_t capture[FMPM_REVERB_RECORD_BYTES];
        const uint8_t *record = NULL;
        if (row) {
            fmpm_reverb_expand_record(capture, factory_reverb_codes[row - 1], factory_reverb_groups,
                                      sizeof(factory_reverb_groups) / sizeof(factory_reverb_groups[0]),
                                      factory_reverb_fields, factory_reverb_dictionary);
            record = capture;
        }
#else
        const uint8_t *record = row ? factory_reverb_records[row - 1] : NULL;
#endif
        unsigned left = record ? record[292] : 255, right = record ? record[293] : 255;
        const float returns[2] = {2.0f * fmpm_mixer_gain(left), 2.0f * fmpm_mixer_gain(right)};
        bool enabled = record && perf->preset.effects[0] != 0 && (returns[0] != 0 || returns[1] != 0);
#if FMPM_CUSTOM_EFFECTS
        /* A muted live return must retain its history and shared-memory layout. */
        if (record && use_profile)
            enabled = perf->preset.effects[0] != 0;
#endif
#if FMPM_FACTORY_DELAY
        int used = enabled ? fmpm_reverb_reset_shared(&fmpm_reverb, record, returns,
                                                      fmpm_effect_history, DEMO_EFFECT_CAPACITY) : -1;
#if !defined(PLAT_HOST) && FMPM_DEMO_PLAYBACK
        if (fmpm_demo_wet_lease && enabled && used < 0)
            fmpm_demo_wet_conflict = true;
#endif
        fmpm_reverb_active = used >= 0;
        fmpm_reverb_history_samples = used >= 0 ? (unsigned)used : 0;
#else
        fmpm_reverb_active = enabled && fmpm_reverb_reset(&fmpm_reverb, record, returns) == 0;
#endif
    }
#if FMPM_CUSTOM_EFFECTS
    if (fmpm_reverb_active && fmpm_effect_capture == NULL) {
        const uint8_t *effects = perf->preset.effects;
        fmpm_reverb.return_gain[0] = 2.0f * fmpm_mixer_gain(fmpm_effect_code(effects[12], effects[13]));
        fmpm_reverb.return_gain[1] = 2.0f * fmpm_mixer_gain(fmpm_effect_code(effects[12], 128u - effects[13]));
    }
#endif
#if FMPM_FACTORY_MODULATION
    if (fmpm_modulation_dirty)
        fmpm_select_modulation();
#endif
    float dry = (float)factory_send_gains[perf->preset.part[0x11] & 127][1] * (1.0f / 32768.0f);
#if FMPM_FACTORY_SOFTWARE_DRIVE
    /* The native insert has its own output path when the parallel direct bus is muted. */
    if (fmpm_drive_active && dry == 0.0f)
        dry = (float)factory_send_gains[127][1] * (1.0f / 32768.0f);
#endif
#if FMPM_FACTORY_SOFTWARE_AMP && FMPM_CUSTOM_EFFECTS
    if (fmpm_amp_patch && !fmpm_amp_patch->system && fmpm_effect_capture == NULL && dry == 0.0f)
        dry = (float)factory_send_gains[127][1] * (1.0f / 32768.0f);
#endif
    float fader = fmpm_insert_fader(perf);
    dry *= fader;
    float pan[2];
    fmpm_pan_gains(perf, pan);
    float send = (float)factory_send_gains[perf->preset.part[0x13] & 127][0] * (2.0f / 32768.0f);
    send *= fader;
#if FMPM_CUSTOM_EFFECTS && FMPM_FACTORY_EQ
    bool custom_amp = fmpm_amp_system_profile();
    if (fmpm_stereo_eq_active || custom_amp) {
        fmpm_mix_custom_variation(perf, mono, stereo, frames, dry, send, pan, fader, custom_amp);
        return;
    }
#endif
#if FMPM_FACTORY_DELAY
    if (fmpm_delay_dirty) {
#if !defined(PLAT_HOST) && FMPM_DEMO_PLAYBACK
        if (!fmpm_select_delay() && fmpm_demo_wet_lease)
            fmpm_demo_wet_conflict = true;
#else
        fmpm_select_delay();
#endif
    }
    if (fmpm_delay_patch
#if FMPM_FACTORY_ROOM3
        /* At the factory CC94 value, preserve the existing mix and Chorus
         * phase until Room 3 receives input. Keep its tail after muting. */
        && (!fmpm_delay_patch->room3 || fmpm_variation_state.room3.elapsed || perf->preset.part[0x14])
#endif
    ) {
        fmpm_mix_delay(perf, mono, stereo, frames, dry, send, pan, fader);
        return;
    }
#endif
    float left = dry * pan[0], right = dry * pan[1];
#if FMPM_FACTORY_MODULATION
    if (fmpm_variation_patch && fmpm_mix_modulation_variation(perf, mono, stereo, frames, dry, send, pan, fader))
        return;
    float modulation[128], input[64];
    if (fmpm_render_modulation(perf, mono, NULL, NULL, fader, modulation, frames)) {
        for (unsigned i = 0; i < frames; ++i) {
            input[i] = mono[i] * send;
            stereo[2 * i] = mono[i] * left;
            stereo[2 * i + 1] = mono[i] * right;
        }
        fmpm_add_modulation(modulation, stereo, input, frames);
        if (fmpm_reverb_active) {
            PLAT_FAR(fmpm_reverb_process)(&fmpm_reverb, frames, input, modulation);
            for (unsigned i = 0; i < 2 * frames; ++i)
                stereo[i] += modulation[i];
        }
    } else
#endif
    if (fmpm_reverb_active) {
        float input[64];
        for (unsigned i = 0; i < frames; ++i)
            input[i] = mono[i] * send;
        PLAT_FAR(fmpm_reverb_process)(&fmpm_reverb, frames, input, stereo);
        for (unsigned i = 0; i < frames; ++i) {
            stereo[2 * i] += mono[i] * left;
            stereo[2 * i + 1] += mono[i] * right;
        }
    } else {
        for (unsigned i = 0; i < frames; ++i) {
            stereo[2 * i] = mono[i] * left;
            stereo[2 * i + 1] = mono[i] * right;
        }
    }
#if FMPM_FACTORY_SOFTWARE_AMP
    if (fmpm_amp_patch && fmpm_amp_patch->system) {
        /* System Amp Simulator and the Variation delays use the same stereo send.
         * Average the panned inputs into the mono amplifier circuit. */
        float amp_send = (float)factory_send_gains[perf->preset.part[0x14] & 127][0] * (1.0f / 32768.0f);
        float input_gain = fmpm_amp_patch->post_insert_send_gain;
        if (input_gain == 0.0f)
            input_gain = 0.5f * (pan[0] + pan[1]);
        float gain = (amp_send * input_gain) * fader;
        float effect[64];
        for (unsigned i = 0; i < frames; ++i)
            effect[i] = mono[i] * gain;
        fmpm_amp_process(&fmpm_amp, frames, effect);
        float left = fmpm_amp_patch->return_gain[0], right = fmpm_amp_patch->return_gain[1];
#if FMPM_CUSTOM_EFFECTS
        fmpm_variation_returns(perf, &left, &right);
#endif
        for (unsigned i = 0; i < frames; ++i) {
            stereo[2 * i] += effect[i] * left;
            stereo[2 * i + 1] += effect[i] * right;
        }
    }
#endif
}
#endif

static inline __attribute__((always_inline)) int32_t fmpm_audio_word(float sample)
{
    union { float sample; uint32_t word; } bits = {.sample = sample};
    uint32_t word = bits.word;
    uint32_t magnitude = word & UINT32_C(0x7fffffff);
    if (magnitude < UINT32_C(0x34000000))
        return 0;
    if (magnitude >= UINT32_C(0x3f800000))
        return word >> 31 ? -8388607 : 8388607;
    unsigned shift = 127u - (magnitude >> 23);
    uint32_t fraction = magnitude & UINT32_C(0x007fffff);
    /* Multiplying a normal binary32 by (2^23 - 1) rounds its
     * significand down by one unit below the midpoint, or by two
     * units at and above it. Drop the remaining fractional bits. */
    int32_t pcm = (int32_t)((UINT32_C(0x007fffff) + fraction - (fraction >> 22)) >> shift);
    return word >> 31 ? -pcm : pcm;
}

#if FMPM_FACTORY_REVERB
/* The timing probe leaves tone and post-DSP synthesis running. Its dry
 * mix retains part level and pan through the normal output conversion. */
static uint32_t fmpm_test_dry_batches;

static void fmpm_dry_gains(float gain[2])
{
    const struct fmpm_performance *perf = &fmpm_voice.performance;
    float level = (float)factory_send_gains[perf->preset.part[0x11] & 127][1] * (1.0f / 32768.0f);
    level *= fmpm_insert_fader(perf);
    fmpm_pan_gains(perf, gain);
    gain[0] = level * gain[0];
    gain[1] = level * gain[1];
}

static void fmpm_render_output(float *mono, float *stereo, unsigned frames)
{
    if (fmpm_test_bypass_output_effects) {
        float gain[2];
        fmpm_dry_gains(gain);
        for (unsigned i = 0; i < frames; ++i) {
            stereo[2 * i] = mono[i] * gain[0];
            stereo[2 * i + 1] = mono[i] * gain[1];
        }
        ++fmpm_test_dry_batches;
        return;
    }
#if FMPM_FACTORY_EQ
    fmpm_apply_inserts(mono, frames);
#endif
    fmpm_mix_reverb(mono, stereo, frames);
}
#elif FMPM_ROM_ONLY
#include "rom_room.inc"
#define fmpm_test_bypass_output_effects false

static void fmpm_render_output(float *mono, float *stereo, unsigned frames)
{
    const struct fmpm_performance *perf = &fmpm_voice.performance;
    const uint8_t *part = perf->preset.part;
    float pan[2];
    fmpm_pan_gains(perf, pan);
    float fader = fmpm_insert_fader(perf);
    float room_fader = fader;
    if (perf->bank == FMPM_INTERNAL_BANK || perf->bank == FMPM_CUSTOM_BANK)
        fader *= (float)factory_send_gains[part[0x11] & 127][1] * (1.0f / 32768.0f);
    /* The Internal slot's dry level controls the direct signal. Its system
     * reverb send can still sound when the dry mix is intentionally silent. */
    if (perf->bank != FMPM_INTERNAL_BANK)
        room_fader = fader;
    const float room_send = (float)part[0x13] * (room_fader / 127.0f);
    for (unsigned j = 0; j < frames; ++j) {
        float direct = mono[j] * fader;
        float left = direct * pan[0], right = direct * pan[1];
        rom_room_sample(mono[j] * room_send, &left, &right);
        stereo[2 * j] = left;
        stereo[2 * j + 1] = right;
    }
}
#endif

#if FMPM_RENDER_PIPELINE && (FMPM_FACTORY_REVERB || FMPM_ROM_ONLY)
enum { FMPM_DEMO_BATCH = 12 };
enum { FMPM_WET_BATCH = 8, FMPM_WET_EDGE = 4 };
enum { FMPM_EFFECT_BATCH = 16, FMPM_DEMO_SBC_BATCH = 12 };
_Static_assert(FMPM_EFFECT_BATCH <= FMPM_NOISE_PREVIEW_FRAMES, "Effect batches fit the noise work slots");
struct fmpm_effect_job {
    unsigned count, cursor;
    bool started, failed;
#if FM1B_BT_AUDIO && !defined(PLAT_HOST)
    bool encode_sbc;
#endif
#if FMPM_NOISE_WORKER
    /* This job's preview is consumed before its mix starts. The worker
     * previews the next batch in the other job while mixing this one. */
    union {
        struct fmpm_noise_preview noise;
        float stereo[2 * FMPM_EFFECT_BATCH];
    };
    struct fmpm_noise_preview *next_noise;
    int32_t *output;
    float gain;
    bool cached_noise;
#endif
    struct fmpm_post_input tone[FMPM_EFFECT_BATCH];
#if !FMPM_NOISE_WORKER
    float stereo[2 * FMPM_EFFECT_BATCH];
#endif
};

/* Both render schedules use this pair exclusively for one callback.
 * After a restart the owner prepares each reply and preview before use. */
#ifndef PLAT_HOST
static struct fmpm_effect_job fmpm_render_jobs[2] __attribute__((section(".noinit.audio_jobs")));
#else
static struct fmpm_effect_job fmpm_render_jobs[2];
#endif

#if FMPM_NOISE_WORKER && FMPM_FACTORY_REVERB
static void fmpm_mix_dry(struct fmpm_effect_job *job, const float *mono)
{
    float gains[2];
    fmpm_dry_gains(gains);
    float level = fmpm_audio.gain;
    float next = level + (job->gain - level) * 0.004f;
    /* Identical inputs to the gain smoother produce the same next
     * binary32 word. Share the PCM conversion when both channels match. */
    if (next == level && gains[0] == gains[1]) {
        for (unsigned i = 0; i < job->count; ++i) {
            int32_t sample = fmpm_audio_word((mono[i] * gains[0]) * level);
            job->output[2 * i] = sample;
            job->output[2 * i + 1] = sample;
        }
    } else {
        for (unsigned i = 0; i < job->count; ++i) {
            level += (job->gain - level) * 0.004f;
            job->output[2 * i] = fmpm_audio_word((mono[i] * gains[0]) * level);
            job->output[2 * i + 1] = fmpm_audio_word((mono[i] * gains[1]) * level);
        }
        fmpm_audio.gain = level;
    }
    ++fmpm_test_dry_batches;
}
#endif

static bool fmpm_post_job(struct fmpm_effect_job *job, float *mono)
{
    job->failed = PLAT_FAR(fmpm_dsp_post_batch)(&fmpm_voice.dsp, job->cursor,
                                              job->tone, job->count, mono) != 0;
    if (!job->failed && !job->started)
        memset(mono, 0, job->count * sizeof(*mono));
    return !job->failed;
}

#if FMPM_NOISE_WORKER
static PLAT_RAM_CODE __attribute__((noinline)) void fmpm_convert_wet_pcm(
    const float *stereo, int32_t *output, unsigned count, float gain)
{
    float level = fmpm_audio.gain;
    float step = (gain - level) * 0.004f;
    if (level + step == level) {
        for (unsigned i = 0; i < count * 2; ++i)
            output[i] = fmpm_audio_word(stereo[i] * level);
    } else {
        for (unsigned i = 0; i < count; ++i) {
            level += step;
            output[2 * i] = fmpm_audio_word(stereo[2 * i] * level);
            output[2 * i + 1] = fmpm_audio_word(stereo[2 * i + 1] * level);
            step = (gain - level) * 0.004f;
        }
        fmpm_audio.gain = level;
    }
}

static void fmpm_wet_pcm(float *mono, float *stereo, int32_t *output, unsigned count, float gain)
{
    fmpm_render_output(mono, stereo, count);
    PLAT_FAR(fmpm_convert_wet_pcm)(stereo, output, count, gain);
}
#endif

static void fmpm_effect_process(struct fmpm_effect_job *job)
{
#if FMPM_NOISE_WORKER
    if (job->next_noise)
        PLAT_FAR(fmpm_dsp_compute_noise)(&fmpm_voice.dsp, job->next_noise);
#endif
    float mono[FMPM_EFFECT_BATCH];
    if (!fmpm_post_job(job, mono))
        return;
#if FMPM_NOISE_WORKER
#if FMPM_FACTORY_REVERB
    if (fmpm_test_bypass_output_effects) {
        fmpm_mix_dry(job, mono);
        return;
    }
#endif
    fmpm_wet_pcm(mono, job->stereo, job->output, job->count, job->gain);
#else
    fmpm_render_output(mono, job->stereo, job->count);
#endif
}

#ifndef PLAT_HOST
static void fmpm_effect_job(uint32_t argument)
{
    struct fmpm_effect_job *job = (void *)(uintptr_t)argument;
    fmpm_effect_process(job);
#if FM1B_BT_AUDIO
    if (job->encode_sbc)
        plat_bta_job();
#endif
}
#endif

#if FMPM_NOISE_WORKER
#ifndef PLAT_HOST
static void fmpm_noise_only_job(uint32_t argument)
{
    PLAT_FAR(fmpm_dsp_compute_noise)(&fmpm_voice.dsp, (void *)(uintptr_t)argument);
}
#endif
static bool fmpm_start_noise_only(struct fmpm_noise_preview *job)
{
#ifndef PLAT_HOST
    return plat_cpu2_run(fmpm_noise_only_job, (uint32_t)(uintptr_t)job);
#else
    PLAT_FAR(fmpm_dsp_compute_noise)(&fmpm_voice.dsp, job);
    return true;
#endif
}
#endif

static bool fmpm_start_effects(struct fmpm_effect_job *job)
{
#ifndef PLAT_HOST
    if (plat_cpu2_run(fmpm_effect_job, (uint32_t)(uintptr_t)job))
        return true;
#endif
    fmpm_effect_process(job);
    return false;
}

/* Only the worker owns the effect state between audio chunks. */
static unsigned fmpm_render_parallel(int32_t *lr, unsigned frames, float gain)
{
    struct fmpm_effect_job *jobs = fmpm_render_jobs;
#if FMPM_NOISE_WORKER
    jobs[0].cached_noise = false;
#endif
    unsigned rendered = 0, written = 0, slot = 0;
    bool pending = false, running = false;
    unsigned batch = FMPM_EFFECT_BATCH;
#if FM1B_BT_AUDIO && !defined(PLAT_HOST)
    int sbc_jobs = plat_bta_streams() ? plat_bta_job_pending() : 0;
#endif
#if FMPM_DEMO_PLAYBACK
    if (fmpm_demo.cursor)
        batch = plat_bta_streams() ? FMPM_DEMO_SBC_BATCH : FMPM_DEMO_BATCH;
#endif
#if FMPM_NOISE_WORKER
    const bool use_noise_worker = plat_ms() >= 3500 && !plat_bta_streams()
#ifndef PLAT_HOST
        && plat_cpu2_on()
#endif
        ;
#endif
    while (rendered < frames || pending) {
        struct fmpm_effect_job *next = &jobs[slot];
        bool ready = rendered < frames;
        if (ready) {
            next->count = frames - rendered < batch ? frames - rendered : batch;
            unsigned phase = fmpm_voice.phase;
            if (phase >= FMPM_SAMPLE_RATE) {
                /* A control tick can replace the post-processing coefficients. */
                if (pending && running) {
                    plat_cpu2_wait();
                    running = false;
                }
                phase -= FMPM_SAMPLE_RATE;
            }
            if (phase + (next->count - 1u) * FMPM_CONTROL_RATE >= FMPM_SAMPLE_RATE) {
                next->count = 1;
                while (phase + next->count * FMPM_CONTROL_RATE < FMPM_SAMPLE_RATE)
                    ++next->count;
            }
            next->cursor = fmpm_voice.cursor;
            next->started = fmpm_voice.control.started;
#if FM1B_BT_AUDIO && !defined(PLAT_HOST)
            /* Give the encoder a full tone batch to run alongside. */
            next->encode_sbc = sbc_jobs > 0 && next->count == batch &&
                frames - rendered - next->count >= batch &&
                phase + (2 * batch - 1u) * FMPM_CONTROL_RATE < FMPM_SAMPLE_RATE;
            sbc_jobs -= next->encode_sbc;
#endif
#if FMPM_NOISE_WORKER
            bool noise_only = false;
            int tick_result = 0;
            if (!next->cached_noise && use_noise_worker && !running) {
                tick_result = fmpm_synth_render_epoch(&fmpm_voice);
                if (!tick_result && fmpm_dsp_preview_noise(&fmpm_voice.dsp, &next->noise, next->count, fmpm_voice.cursor)) {
                    noise_only = fmpm_start_noise_only(&next->noise);
                    next->cached_noise = noise_only;
                }
            }
            fmpm_voice.dsp.noise_preview = next->cached_noise ? &next->noise : NULL;
            fmpm_voice.dsp.defer_pressure_output = use_noise_worker;
            fmpm_voice.dsp.noise_frame = 0;
            fmpm_voice.dsp.noise_ready = 0;
            fmpm_voice.dsp.noise_used = false;
#endif
            if (
#if FMPM_NOISE_WORKER
                tick_result ||
#endif
                fmpm_synth_render_tone(&fmpm_voice, next->tone, next->count) != 0) {
                fmpm_audio.failed = true;
                ready = false;
                rendered = frames;
            }
#if FMPM_NOISE_WORKER
            fmpm_voice.dsp.defer_pressure_output = false;
            fmpm_voice.dsp.noise_preview = NULL;
#ifndef PLAT_HOST
            if (noise_only)
                plat_cpu2_wait();
#endif
            if (ready && next->cached_noise)
                fmpm_dsp_commit_noise(&fmpm_voice.dsp, &next->noise);
#endif
        }
        if (pending && running)
            plat_cpu2_wait();
        struct fmpm_effect_job *job = &jobs[slot ^ 1u];
        if (pending && job->failed) {
            fmpm_audio.failed = true;
            return written;
        }

#if FMPM_NOISE_WORKER
        if (ready) {
            next->output = lr + 2 * rendered;
            next->gain = gain;
            next->next_noise = NULL;
            job->cached_noise = false;
            unsigned phase = fmpm_voice.phase;
            unsigned ahead = frames - rendered - next->count;
            if (ahead && phase < FMPM_SAMPLE_RATE && use_noise_worker) {
                unsigned limit = 1 + (FMPM_SAMPLE_RATE - 1 - phase) / FMPM_CONTROL_RATE;
                if (ahead > batch)
                    ahead = batch;
                if (ahead > limit)
                    ahead = limit;
                job->cached_noise = fmpm_dsp_preview_noise(&fmpm_voice.dsp, &job->noise, ahead, fmpm_voice.cursor);
                if (job->cached_noise)
                    next->next_noise = &job->noise;
            }
        }
#endif
        /* Convert the completed batch while the worker mixes the next one. */
        running = ready && fmpm_start_effects(next);
        if (pending) {
#if FMPM_NOISE_WORKER
            written += job->count;
#else
            for (unsigned j = 0; j < job->count; ++j, ++written) {
                fmpm_audio.gain += (gain - fmpm_audio.gain) * 0.004f;
                lr[2 * written] = fmpm_audio_word(job->stereo[2 * j] * fmpm_audio.gain);
                lr[2 * written + 1] = fmpm_audio_word(job->stereo[2 * j + 1] * fmpm_audio.gain);
            }
#endif
        }
        pending = ready;
        if (ready) {
            rendered += next->count;
            slot ^= 1;
        }
    }
    return written;
}

#if (FMPM_DEMO_PLAYBACK || FMPM_ROM_ONLY) && FMPM_NOISE_WORKER
static void fmpm_demo_tone(struct fmpm_effect_job *job)
{
    job->failed = fmpm_synth_render_tone(&fmpm_voice, job->tone, job->count) != 0;
}

#ifndef PLAT_HOST
static void fmpm_demo_tone_job(uint32_t argument)
{
    fmpm_demo_tone((void *)(uintptr_t)argument);
}

/* The tone core stays in one job for the DMA block. Each core owns the
 * shared slot in turn, publishing only after the preceding work is complete. */
struct fmpm_tone_mailbox {
    struct fmpm_effect_job *volatile ready;
    volatile bool stop;
    float *post;
};

static void fmpm_demo_tone_loop(uint32_t argument)
{
    struct fmpm_tone_mailbox *box = (void *)(uintptr_t)argument;
    for (;;) {
        struct fmpm_effect_job *job = box->ready;
        if (!job) {
            if (box->stop)
                return;
            fm1_cpu1_pause();
            continue;
        }
        fm1_cpu1_sync();
        if (box->post)
            fmpm_post_job(job, box->post);
        else
            fmpm_demo_tone(job);
        fm1_cpu1_sync();
        box->ready = NULL;
    }
}

static bool fmpm_demo_tone_complete(const struct fmpm_tone_mailbox *box)
{
    uint32_t start = fm1_ticks();
    unsigned polls = 0;
    while (box->ready) {
        fm1_cpu1_pause();
        if ((++polls & 15u) == 0 && fm1_ticks() - start > 2500u * FM1_TICKS_PER_US)
            return false;
    }
    fm1_cpu1_sync();
    return true;
}
#endif

static bool fmpm_demo_mix(struct fmpm_effect_job *job)
{
    fmpm_effect_process(job);
    return !job->failed;
}

/* Keep the serial tone recurrence on the core that does not service
 * panel, USB or audio interrupts. The refill core computes the next
 * independent noise preview and mixes the previous completed tone batch.
 * Finish that mix before a control tick replaces its coefficients. */
static unsigned fmpm_render_demo_parallel(int32_t *lr, unsigned frames, float gain)
{
    unsigned rendered = 0, written = 0, slot = 0;
    struct fmpm_effect_job *pending = NULL;
    struct fmpm_effect_job *deferred_mix = NULL;
    float deferred_mono[FMPM_EFFECT_BATCH];
    _Static_assert(FMPM_DEMO_BATCH <= FMPM_EFFECT_BATCH &&
                   FMPM_WET_BATCH <= FMPM_EFFECT_BATCH &&
                   FMPM_DEMO_SBC_BATCH <= FMPM_EFFECT_BATCH,
                   "All render batches fit their work slots");
    const unsigned batch =
#if FMPM_DEMO_PLAYBACK && !FMPM_ROM_ONLY
        !fmpm_test_bypass_output_effects && fmpm_demo.cursor ? FMPM_WET_BATCH :
#endif
        FMPM_DEMO_BATCH;
#ifndef PLAT_HOST
    struct fmpm_tone_mailbox box = {0};
    bool streaming = !fmpm_test_bypass_output_effects &&
                     plat_cpu2_run(fmpm_demo_tone_loop, (uint32_t)(uintptr_t)&box);
#endif

    while (rendered < frames) {
        if (pending && fmpm_voice.phase >= FMPM_SAMPLE_RATE) {
            /* Post filters use this epoch's DSP coefficients. The mixer
             * uses the preset, which holds for the entire callback. */
            if (fmpm_test_bypass_output_effects) {
                if (!fmpm_demo_mix(pending))
                    goto failed;
                written += pending->count;
            } else {
                /* Envelopes and vibrato can advance alongside the last
                 * post batch. Apply their words after that batch drains. */
#ifndef PLAT_HOST
                if (streaming) {
                    box.post = deferred_mono;
                    fm1_cpu1_sync();
                    box.ready = pending;
                }
#endif
                int pressure = fmpm_synth_prepare_epoch(&fmpm_voice);
#ifndef PLAT_HOST
                if (streaming) {
                    if (!fmpm_demo_tone_complete(&box) || pending->failed)
                        goto failed;
                    box.post = NULL;
                } else
#endif
                if (!fmpm_post_job(pending, deferred_mono))
                    goto failed;
                if (fmpm_synth_commit_epoch(&fmpm_voice, pressure) != 0)
                    goto failed;
                deferred_mix = pending;
            }
            pending = NULL;
        }
        if (fmpm_voice.phase >= FMPM_SAMPLE_RATE && fmpm_synth_render_epoch(&fmpm_voice) != 0)
            goto failed;

        struct fmpm_effect_job *next = &fmpm_render_jobs[slot];
        unsigned count = frames - rendered;
        unsigned epoch = 1u + (FMPM_SAMPLE_RATE - 1u - fmpm_voice.phase) / FMPM_CONTROL_RATE;
        if (count > epoch)
            count = epoch;
        unsigned edge = fmpm_test_bypass_output_effects ? 8u : FMPM_WET_EDGE;
        if (edge > batch)
            edge = batch;
        if (!pending && count > edge) {
            count = edge;
        } else if (count > batch && count - batch >= edge) {
            count = batch;
        } else if (count > edge && count - edge < batch) {
            /* Let a short final mix drain before the next coefficient tick
             * or the DMA handoff. */
            count -= edge;
        }
        next->count = count;
        next->cursor = fmpm_voice.cursor;
        next->started = fmpm_voice.control.started;
        next->output = lr + 2u * rendered;
        next->gain = gain;
        next->next_noise = NULL;

        struct fmpm_dsp *dsp = &fmpm_voice.dsp;
        bool preview = fmpm_dsp_preview_noise(dsp, &next->noise, count, next->cursor);
        if (preview)
            next->noise.tap_first = FMPM_NOISE_PREVIEW_STEP;
        dsp->noise_preview = preview ? &next->noise : NULL;
        dsp->defer_pressure_output = true;
        dsp->noise_frame = 0;
        dsp->noise_ready = 0;
        dsp->noise_used = false;

        bool running = false;
#ifndef PLAT_HOST
        if (streaming) {
            fm1_cpu1_sync();
            box.ready = next;
            running = true;
        } else {
            running = plat_cpu2_run(fmpm_demo_tone_job, (uint32_t)(uintptr_t)next);
        }
#endif
        if (preview)
            PLAT_FAR(fmpm_dsp_compute_noise)(dsp, &next->noise);
        if (!running)
            fmpm_demo_tone(next);
        if (deferred_mix) {
            fmpm_wet_pcm(deferred_mono, deferred_mix->stereo, deferred_mix->output,
                         deferred_mix->count, deferred_mix->gain);
            written += deferred_mix->count;
            deferred_mix = NULL;
        }
        if (pending && fmpm_demo_mix(pending))
            written += pending->count;
        if (running) {
#ifndef PLAT_HOST
            if (streaming ? !fmpm_demo_tone_complete(&box) : plat_cpu2_wait() != 0)
                goto failed;
#endif
        }
        if (preview)
            fmpm_dsp_commit_noise(dsp, &next->noise);
        dsp->noise_preview = NULL;
        dsp->defer_pressure_output = false;
        if (next->failed || (pending && pending->failed))
            goto failed;

        pending = next;
        rendered += count;
        slot ^= 1u;
    }
    if (pending) {
        if (!fmpm_demo_mix(pending))
            goto failed;
        written += pending->count;
    }
#ifndef PLAT_HOST
    if (streaming) {
        box.stop = true;
        if (plat_cpu2_wait() != 0)
            fmpm_audio.failed = true;
    }
#endif
    return written;

failed:
#ifndef PLAT_HOST
    if (streaming) {
        box.stop = true;
        plat_cpu2_wait();
    }
#endif
    fmpm_audio.failed = true;
    return written;
}
#endif
#endif

#if FMPM_DEMO_PLAYBACK && FMPM_NOISE_WORKER && !FMPM_ROM_ONLY
/* Use the tone-core schedule for the live presets verified with it. */
static inline bool fmpm_live_tone_schedule(void)
{
    unsigned program = fmpm_voice.performance.program;
    return fmpm_voice.performance.bank == 0 &&
           (program == 36 || program == 52 || program == 103);
}
#endif

void app_render(int32_t *lr, uint32_t frames, uint32_t master_q12)
{
#if FMPM_DEMO_PLAYBACK
    unsigned demo_action = fmpm_requests.demo_action;
    fmpm_requests.demo_action = 0;
    if (demo_action == 1 || fmpm_panic_pending)
        fmpm_demo_stop();
#endif
    if (!fmpm_muted && !fmpm_audio.failed) {
        if (fmpm_panic_pending) {
            fmpm_channel_message(0xb0, 120, 0);
            fmpm_audio.last_wind_input = MIDI_INPUTS;
            fmpm_audio.keys = fmpm_panel_keys();
            fmpm_audio.gain = 0.0f;
            fmpm_panic_pending = false;
        }
        fmpm_apply_panel_requests();
        fmpm_editor_audio();
#if FMPM_DEMO_PLAYBACK
        if (demo_action >= 2 && !fmpm_panic_pending)
            fmpm_demo_start(demo_action - 2);
#endif
        if (plat_usb_lost())
            fmpm_drop_input(PORT_USB, false);
#ifndef PLAT_HOST
        if (plat_trs_lost())
            fmpm_drop_input(PORT_TRS, true);
        uint32_t ble_lost = plat_ble_midi_lost();
        if (ble_lost & TO_BLE_HOST)
            fmpm_drop_input(PORT_BLE, true);
        if (ble_lost & TO_BLE_DEV)
            fmpm_drop_input(MIDI_BLE_DEVICE, true);
#endif
        fmpm_check_ble_inputs();
        fmpm_read_midi();
        if (!fmpm_audio.failed) {
#if FMPM_DEMO_PLAYBACK
            if (fmpm_demo.cursor) {
                fmpm_demo_play(frames);
                fmpm_audio.keys = fmpm_panel_keys();
            } else
#endif
            {
                fmpm_check_active_sense();
                fmpm_read_keys();
                if (fmpm_voice.performance.breath_mode == FMPM_BREATH_TOUCH)
                    fmpm_touch_tick(frames);
            }
        }
    }

    uint32_t i = 0;
    float gain = (float)master_q12 * (1.0f / 4096.0f);
#if FMPM_RENDER_PIPELINE && (FMPM_FACTORY_REVERB || FMPM_ROM_ONLY)
    if (!fmpm_muted && !fmpm_audio.failed) {
        if (!fmpm_audio.wx_expand
#if FMPM_DEMO_PLAYBACK
            || fmpm_demo.cursor
#endif
        ) {
#if (FMPM_DEMO_PLAYBACK || FMPM_ROM_ONLY) && FMPM_NOISE_WORKER
            if (!plat_bta_streams() && plat_ms() >= 3500u
#ifndef PLAT_HOST
                && plat_cpu2_on()
#endif
            )
                i = fmpm_render_demo_parallel(lr, frames, gain);
            else
#endif
                i = fmpm_render_parallel(lr, frames, gain);
        } else {
            /* Finish the previous span's worker jobs before applying the next
             * WX bend step. The step stays on the original sample boundary. */
            while (!fmpm_audio.failed && i < frames) {
                unsigned count = fmpm_wx_render_count(frames - i);
                i += fmpm_render_parallel(lr + 2 * i, count, gain);
            }
        }
    }
#endif
    while (!fmpm_muted && !fmpm_audio.failed && i < frames) {
        float mono[64];
        uint32_t count = frames - i;
        if (count > 64)
            count = 64;
        count = fmpm_wx_render_count(count);
        if (fmpm_synth_render(&fmpm_voice, mono, count) != 0) {
            fmpm_audio.failed = true;
            break;
        }
#if FMPM_FACTORY_REVERB || FMPM_ROM_ONLY
        float stereo[128];
        fmpm_render_output(mono, stereo, count);
#else
#if FMPM_FACTORY_EQ
        fmpm_apply_inserts(mono, count);
#endif
        float pan[2];
        fmpm_pan_gains(&fmpm_voice.performance, pan);
        float fader = fmpm_insert_fader(&fmpm_voice.performance);
        if (fmpm_voice.performance.bank == FMPM_INTERNAL_BANK || fmpm_voice.performance.bank == FMPM_CUSTOM_BANK)
            fader *= (float)factory_send_gains[fmpm_voice.performance.preset.part[0x11] & 127][1] *
                     (1.0f / 32768.0f);
#endif
        for (uint32_t j = 0; j < count; ++j, ++i) {
            fmpm_audio.gain += (gain - fmpm_audio.gain) * 0.004f;
#if FMPM_FACTORY_REVERB || FMPM_ROM_ONLY
            lr[2 * i] = fmpm_audio_word(stereo[2 * j] * fmpm_audio.gain);
            lr[2 * i + 1] = fmpm_audio_word(stereo[2 * j + 1] * fmpm_audio.gain);
#else
            float direct = (mono[j] * fader) * fmpm_audio.gain;
            lr[2 * i] = fmpm_audio_word(direct * pan[0]);
            lr[2 * i + 1] = fmpm_audio_word(direct * pan[1]);
#endif
        }
    }
    for (; i < frames; ++i)
        lr[2 * i] = lr[2 * i + 1] = 0;
    fmpm_publish();
}

void app_panic(void)
{
    /* Used before the platform stops audio for an update or restart. */
    fmpm_muted = true;
    fmpm_panic_pending = true;
}

#include "voice_editor.inc"

static const struct {
    enum fmpm_page page;
    const char *name;
} fmpm_global_pages[] = {
    {FMPM_WIND, "Wind"},
#if FM1B_USB_HOST
    {FMPM_USB, "USB"},
#endif
#if FM1B_BLE_CENTRAL
    {FMPM_PAIR, "Bluetooth MIDI"},
#endif
#if FM1B_BT_AUDIO
    {FMPM_AUDIO_OUTPUT, "Bluetooth audio"},
#endif
    {FMPM_DIAGNOSTICS, "Diagnostics"},
    {FMPM_BREATH_SETUP, "Breath"},
    {FMPM_TOUCH_SETUP, "Touch EG"},
    {FMPM_MIDI_SETUP, "MIDI Setup"},
    {FMPM_MIDI_THRU, "MIDI Thru"},
    {FMPM_MODULE, "Sound module"},
    {FMPM_TUNING, "System tuning"},
    {FMPM_DUMP_OUT, "Dump Out"},
    {FMPM_INITIALIZE, "Initialize"},
};

enum { WIND_CHANNEL, WIND_INPUT, WIND_CURVE, WIND_LIP, WIND_FIELDS };
enum { OCTAVE_MIN = -2, OCTAVE_MAX = 2 };
#if FM1B_BT_AUDIO
enum { AUDIO_DEVICE, AUDIO_SCAN, AUDIO_CONNECT, AUDIO_RECONNECT, AUDIO_DISCONNECT, AUDIO_OUTPUT, AUDIO_FIELDS };
#endif

static void fmpm_panel_lights(void)
{
    uint32_t dim = 1u << B_HOME, bright = 0;
    int octave = fmpm_ui.octave;
    uint32_t octave_available = ((uint32_t)(octave > OCTAVE_MIN) << B_OCTDN) |
                                ((uint32_t)(octave < OCTAVE_MAX) << B_OCTUP);
    uint32_t octave_active = ((uint32_t)(octave < 0) << B_OCTDN) | ((uint32_t)(octave > 0) << B_OCTUP);
    dim |= octave_available;
    bright |= octave_available & octave_active;

    const uint32_t voice_modes = (1u << B_EDIT) | (1u << B_FX) | (1u << B_ENV) | (1u << B_LFO);
    const uint32_t select = 1u << B_SEL, save = 1u << B_SAVE;
    switch (fmpm_ui.page) {
    case FMPM_HOME:
        bright |= 1u << B_HOME;
        dim |= voice_modes | select | save | (1u << B_GLO);
#if FMPM_DEMO_PLAYBACK
        dim |= 1u << B_SEQ;
#endif
        break;
    case FMPM_VOICE_EDITOR:
        bright |= fmpm_editor.group >= EDIT_REVERB ? 1u << B_FX : 1u << B_EDIT;
        if (fmpm_editor.phase == VOICE_EDITOR_FIELDS) {
            if (fmpm_editor.group == EDIT_FILTER_EG)
                bright |= 1u << B_ENV;
            if (fmpm_editor.group == EDIT_VIBRATO)
                bright |= 1u << B_LFO;
        }
        if (fmpm_editor.phase == VOICE_EDITOR_FIELDS || fmpm_editor.phase == VOICE_EDITOR_MENU)
            dim |= voice_modes | (fmpm_editor.changed ? save : 0);
        if (fmpm_editor.phase == VOICE_EDITOR_DESTINATION || fmpm_editor.phase == VOICE_EDITOR_EXIT)
            dim |= save;
        if (fmpm_editor.phase == VOICE_EDITOR_MENU || fmpm_editor.phase == VOICE_EDITOR_DESTINATION ||
            fmpm_editor.phase == VOICE_EDITOR_EXIT)
            dim |= select;
        break;
#if FMPM_DEMO_PLAYBACK
    case FMPM_DEMOS:
        bright |= 1u << B_SEQ;
        dim |= LED_PLAY_GREEN;
        if (fmpm_display.demo_playing)
            bright |= LED_PLAY_GREEN;
        break;
#endif
    case FMPM_WIND:
    case FMPM_BREATH_SETUP:
    case FMPM_TOUCH_SETUP:
    case FMPM_MIDI_SETUP:
    case FMPM_MIDI_THRU:
    case FMPM_MODULE:
    case FMPM_TUNING:
        dim |= save;
        bright |= 1u << B_GLO;
        break;
    case FMPM_PAIR:
    case FMPM_GLOBAL:
    case FMPM_USB:
    case FMPM_DUMP_OUT:
    case FMPM_INITIALIZE:
        dim |= select;
        bright |= 1u << B_GLO;
        break;
#if FM1B_BT_AUDIO
    case FMPM_AUDIO_OUTPUT:
        if (fmpm_bt.field != AUDIO_DEVICE)
            dim |= select;
        bright |= 1u << B_GLO;
        break;
#endif
    case FMPM_DIAGNOSTICS:
        bright |= 1u << B_GLO;
        break;
    }
    uint32_t keys = plat_keys();
    uint32_t idle_keys = ((1u << NKEYS) - 1u) & ~keys;
#ifdef PLAT_GLOW_MID
    plat_lights(bright, keys, dim & ~bright, idle_keys, PLAT_GLOW_MID);
#else
    plat_lights(bright, keys, dim & ~bright, idle_keys, 2);
#endif
}

#include "controller_menu.inc"

static void fmpm_wind_input(int select, int value, uint32_t pressed)
{
    static const uint8_t inputs[] = {FMPM_BREATH_CC2, FMPM_BREATH_CC11, FMPM_BREATH_YAMAHA};
    fmpm_ui.wind_field = (uint8_t)fmpm_menu_step(fmpm_ui.wind_field, select, WIND_FIELDS);
    if (value) {
        switch (fmpm_ui.wind_field) {
        case WIND_CHANNEL:
            fmpm_ui.channel = fmpm_menu_step(fmpm_ui.channel, value, FMPM_MIDI_OFF + 1);
            if (fmpm_ui.controller.note_filter < FMPM_MIDI_ALL && fmpm_ui.channel < FMPM_MIDI_ALL)
                fmpm_ui.controller.note_filter = (uint8_t)fmpm_ui.channel;
            break;
        case WIND_INPUT: {
            unsigned input = fmpm_ui.breath_input == FMPM_BREATH_CC2 ? 0 :
                fmpm_ui.breath_input == FMPM_BREATH_CC11 ? 1 : 2;
            fmpm_ui.breath_input = inputs[fmpm_menu_step(input, value, 3)];
            break;
        }
        case WIND_CURVE:
            fmpm_ui.breath_curve = clamp(fmpm_ui.breath_curve + clamp(value, -32, 32),
                                        -BREATH_CURVE_LIMIT, BREATH_CURVE_LIMIT);
            break;
        case WIND_LIP:
            fmpm_ui.wx_expand = value > 0;
            break;
        }
        fmpm_ui.save_result = FMPM_SAVE_READY;
    }
    if (pressed & (1u << B_SAVE))
        fmpm_ui.save_pending = true;
}

void app_input_only(void)
{
    uint32_t btn = plat_buttons(), pressed = btn & ~fmpm_ui.buttons;
    fmpm_ui.buttons = btn;
    int octave_step = !!(pressed & (1u << B_OCTUP)) - !!(pressed & (1u << B_OCTDN));
    int octave = clamp(fmpm_ui.octave + octave_step, OCTAVE_MIN, OCTAVE_MAX);
    if (octave != fmpm_ui.octave) {
        fmpm_ui.octave = octave;
        uint32_t lock = plat_lock();
        fmpm_requests.octave = fmpm_ui.octave;
        plat_unlock(lock);
        fmpm_ui.save_result = FMPM_SAVE_READY;
        fmpm_ui.redraw = true;
    }
    enum fmpm_page previous = fmpm_ui.page;
    if ((previous == FMPM_HOME || previous == FMPM_VOICE_EDITOR) && fmpm_editor_buttons(pressed)) {
        fmpm_panel_lights();
        return;
    }
    int select = plat_enc(EN_SELECT), program = plat_enc(EN_PRESET), value = plat_enc(EN_K1);
    bool enter = pressed & (1u << B_SEL);
    if (pressed & (1u << B_HOME)) {
        fmpm_ui.page = FMPM_HOME;
    } else if (pressed & (1u << B_GLO)) {
        if (previous == FMPM_HOME) {
            fmpm_ui.page = FMPM_WIND;
            fmpm_ui.wind_field = WIND_CHANNEL;
            fmpm_ui.global_item = 0;
        } else if (previous == FMPM_GLOBAL) {
            fmpm_ui.page = FMPM_WIND;
            fmpm_ui.wind_field = WIND_CHANNEL;
        } else {
            fmpm_ui.page = FMPM_GLOBAL;
        }
#if FMPM_DEMO_PLAYBACK
    } else if (pressed & (1u << B_SEQ) && previous == FMPM_HOME) {
        fmpm_ui.page = FMPM_DEMOS;
#endif
    }

    int bank_step = 0, program_step = 0;
    switch (fmpm_ui.page) {
    case FMPM_HOME:
        bank_step = select % FMPM_BANK_STEPS + enter;
        program_step = program;
        break;
    case FMPM_GLOBAL:
        fmpm_ui.global_item = (uint8_t)fmpm_menu_step(fmpm_ui.global_item, select,
            sizeof(fmpm_global_pages) / sizeof(fmpm_global_pages[0]));
        if (enter) {
            fmpm_ui.page = fmpm_global_pages[fmpm_ui.global_item].page;
            fmpm_ui.wind_field = 0;
            fmpm_ui.save_result = FMPM_SAVE_READY;
            fmpm_ui.pair_event = BTDEV_NONE;
            fmpm_ui.initialize_confirm = FMPM_INIT_NONE;
        }
        break;
    case FMPM_DUMP_OUT:
        if (!fmpm_panel_dump.scope) {
            fmpm_ui.wind_field = (uint8_t)fmpm_menu_step(fmpm_ui.wind_field, select, FMPM_DUMP_TYPES);
            if (value)
                fmpm_ui.controller.dump_interval = (uint8_t)clamp(fmpm_ui.controller.dump_interval + clamp(value, -4, 4), 0, 4);
            if (enter) {
                fmpm_ui.save_result = FMPM_SAVE_READY;
                fmpm_start_panel_dump(fmpm_ui.wind_field);
            }
        }
        if (pressed & (1u << B_SAVE))
            fmpm_ui.save_pending = true;
        break;
    case FMPM_INITIALIZE:
        if (!fmpm_ui.initialize_confirm)
            fmpm_ui.wind_field = (uint8_t)fmpm_menu_step(fmpm_ui.wind_field, select, 2);
        if (enter) {
            if (fmpm_ui.initialize_confirm) {
                fmpm_ui.initialize_pending = fmpm_ui.initialize_confirm;
                fmpm_ui.initialize_confirm = FMPM_INIT_NONE;
            } else {
                fmpm_ui.initialize_confirm = (uint8_t)(FMPM_INIT_SYSTEM + fmpm_ui.wind_field);
                fmpm_ui.save_result = FMPM_SAVE_READY;
            }
        }
        break;
    case FMPM_WIND:
        fmpm_wind_input(select, value, pressed);
        break;
    case FMPM_BREATH_SETUP:
    case FMPM_TOUCH_SETUP:
    case FMPM_MIDI_SETUP:
    case FMPM_MIDI_THRU:
    case FMPM_MODULE:
        fmpm_controller_input(select, value, pressed);
        break;
    case FMPM_TUNING:
        fmpm_ui.wind_field = (uint8_t)fmpm_menu_step(fmpm_ui.wind_field, select, 3);
        if (value) {
            struct fmpm_controller_setup *ctl = &fmpm_ui.controller;
            int step = clamp(value, -1024, 1024);
            if (fmpm_ui.wind_field == 0)
                ctl->master_tuning = (int16_t)clamp(ctl->master_tuning + step, -1024, 1023);
            else if (fmpm_ui.wind_field == 1)
                ctl->system_transpose = (int8_t)clamp(ctl->system_transpose + step, -24, 24);
            else
                ctl->master_volume = (uint8_t)clamp(ctl->master_volume + step, 0, 127);
            fmpm_ui.save_result = FMPM_SAVE_READY;
        }
        if (pressed & (1u << B_SAVE))
            fmpm_ui.save_pending = true;
        break;
    case FMPM_USB:
        if (enter)
            fmpm_ui.usb_toggle = true;
        break;
    case FMPM_PAIR:
        if (select) {
            btdev_choose(btdev_pick() + clamp(select, -8, 8));
            fmpm_ui.pair_event = BTDEV_NONE;
        }
        if (enter) {
            fmpm_ui.pair_event = btdev_save();
            app_say("Bluetooth MIDI", btdev_word(fmpm_ui.pair_event));
        }
        break;
#if FM1B_BT_AUDIO
    case FMPM_AUDIO_OUTPUT:
        fmpm_bt.field = (uint8_t)fmpm_menu_step(fmpm_bt.field, select, AUDIO_FIELDS);
        if (fmpm_bt.field == AUDIO_DEVICE && value) {
            int device = clamp(fmpm_bt.device + clamp(value, -8, 8), 0, 15);
            if (plat_bta_found(device, NULL))
                fmpm_bt.device = device;
        } else if (enter && fmpm_bt.field != AUDIO_DEVICE) {
            if (fmpm_bt.field == AUDIO_SCAN)
                fmpm_bt.device = 0;
            fmpm_bt.actions |= 1u << (fmpm_bt.field - 1u);
        }
        break;
#endif
    default:
        break;
    }

#if FMPM_DEMO_PLAYBACK
    unsigned demo_action = 0;
    if (fmpm_ui.page == FMPM_DEMOS) {
        if (select) {
            fmpm_ui.demo_index = (uint8_t)fmpm_menu_step(fmpm_ui.demo_index, select, DEMO_COUNT);
            demo_action = 1;
        }
        if (pressed & (1u << B_PLAY))
            demo_action = fmpm_display.demo_playing ? 1 : fmpm_ui.demo_index + 2u;
    } else if (previous == FMPM_DEMOS) {
        demo_action = 1;
    }
#endif
    bool wind_changed = value && (fmpm_ui.page == FMPM_WIND || fmpm_ui.page >= FMPM_BREATH_SETUP);
    if (bank_step || program_step || wind_changed
#if FMPM_DEMO_PLAYBACK
        || demo_action
#endif
    ) {
        uint32_t lock = plat_lock();
#if FMPM_DEMO_PLAYBACK
        if (demo_action)
            fmpm_requests.demo_action = (uint8_t)demo_action;
#endif
        fmpm_requests.bank_step = (fmpm_requests.bank_step + bank_step) % FMPM_BANK_STEPS;
        /* Preserve both directions for 128 factory programs and any set of six Custom slots. */
        fmpm_requests.program_step = (fmpm_requests.program_step + program_step % 1920) % 1920;
        if (wind_changed) {
            fmpm_requests.channel = fmpm_ui.channel;
            fmpm_requests.breath_curve = fmpm_ui.breath_curve;
            fmpm_requests.breath_input = fmpm_ui.breath_input;
            fmpm_requests.wx_expand = fmpm_ui.wx_expand;
            if (fmpm_requests.controller.device != fmpm_ui.controller.device ||
                fmpm_requests.controller.receive_sysex != fmpm_ui.controller.receive_sysex) {
                fmpm_publish_sysex_setup(&fmpm_ui.controller);
                app_custom_usb_reset();
            }
            fmpm_requests.controller = fmpm_ui.controller;
        }
        plat_unlock(lock);
    }
    fmpm_ui.redraw |= previous != fmpm_ui.page || select || value || bank_step || program_step || enter;
    fmpm_panel_lights();
}

static unsigned fmpm_number(char out[4], unsigned n)
{
    unsigned count = 0;
    if (n >= 100)
        out[count++] = (char)('0' + n / 100);
    if (n >= 10)
        out[count++] = (char)('0' + n / 10 % 10);
    out[count++] = (char)('0' + n % 10);
    out[count] = '\0';
    return count;
}

void app_say(const char *first, const char *second)
{
    char phrase[48];
    unsigned used = 0;
    while (*first && used < sizeof(phrase) - 2)
        phrase[used++] = *first++;
    if (*second && used < sizeof(phrase) - 2)
        phrase[used++] = ' ';
    while (*second && used < sizeof(phrase) - 1)
        phrase[used++] = *second++;
    phrase[used] = '\0';
    ann_say(phrase, 0, ANN_NOW);
}

#include "panel_lcd.inc"

void app_ui_init(void)
{
#ifdef APP_TOUCH
    touch_on(1);
#endif
    fmpm_ui.redraw = true;
    fmpm_muted = false;
}

void app_frame(void)
{
    app_input_only();
#if FM1B_BT_AUDIO
    fmpm_bt_update();
#endif
    fmpm_save_custom_voice();
    fmpm_internal_midi();
    if (fmpm_ui.initialize_pending) {
        fmpm_initialize_setup(fmpm_ui.initialize_pending);
        fmpm_ui.initialize_pending = FMPM_INIT_NONE;
    }
    if (fmpm_ui.save_pending) {
        fmpm_ui.save_pending = false;
        fmpm_save_wind_setup();
    }
    if (fmpm_ui.usb_toggle) {
        fmpm_ui.usb_toggle = false;
        plat_usb_host(fmpm_ui.usb_state == USBH_OFF);
    }
    int usb_state = plat_usb_host_state();
    if (usb_state != fmpm_ui.usb_state) {
        fmpm_ui.usb_state = usb_state;
        fmpm_ui.redraw |= fmpm_ui.page == FMPM_USB;
    }
#if FM1B_BLE_CENTRAL
    btdev_page(fmpm_ui.page == FMPM_PAIR);
    int devices = btdev_count();
    if (devices != fmpm_ui.devices) {
        btdev_choose(btdev_pick());
        fmpm_ui.devices = devices;
        fmpm_ui.redraw |= fmpm_ui.page == FMPM_PAIR;
    }
    for (int event; (event = btdev_event()) != BTDEV_NONE;) {
        if (event == BTDEV_CONNECTED || event == BTDEV_NO_ANSWER || event == BTDEV_LOST) {
            fmpm_ui.pair_event = event;
            fmpm_ui.redraw |= fmpm_ui.page == FMPM_PAIR;
        }
    }
#endif
    uint32_t lock = plat_lock();
    struct fmpm_panel_view view = fmpm_display;
    bool redraw = fmpm_ui.redraw;
    fmpm_ui.redraw = false;
    plat_unlock(lock);

    if (ann_on() && ann_where())
        app_say("Preset", view.name);
    ann_tick(plat_ms());
    uint32_t now = plat_ms();
    bool stats_changed = false;
    if (fmpm_ui.page == FMPM_DIAGNOSTICS && (redraw || now - fmpm_ui.audio_stats_at >= 250u)) {
        uint32_t cpu = plat_cpu_pct(), xruns = plat_xruns();
        stats_changed = cpu != fmpm_ui.audio_cpu || xruns != fmpm_ui.audio_xruns;
        fmpm_ui.audio_cpu = cpu;
        fmpm_ui.audio_xruns = xruns;
        fmpm_ui.audio_stats_at = now;
    }
    bool activity = view.midi_seen && now - view.midi_at < 450u;
    struct fmpm_panel_view *past = &fmpm_ui.previous;
    bool patch_changed = view.bank != past->bank || view.program != past->program ||
                         view.channel != past->channel;
#if FMPM_DEMO_PLAYBACK
    if (fmpm_ui.page == FMPM_DEMOS)
        patch_changed = view.demo_playing != past->demo_playing;
#endif
    if (redraw || patch_changed || view.failed != past->failed)
        fmpm_draw_patch(&view);
    bool status_changed = redraw || stats_changed || view.port != past->port ||
                          activity != fmpm_ui.previous_activity;
    if (status_changed || (view.breath != past->breath && now - fmpm_ui.meter_at >= 32u)) {
        if (status_changed)
            fmpm_draw_status(&view, activity, 120);
        else
            fmpm_update_lcd_meter(past->breath, view.breath);
        past->breath = view.breath;
        fmpm_ui.meter_at = now;
        fmpm_ui.previous_activity = activity;
    }
    view.breath = past->breath;
    *past = view;
}

#ifdef PLAT_HOST
int app_expect(const char *what, int *value)
{
    if (strcmp(what, "page") == 0)
        *value = fmpm_ui.page;
    else if (strcmp(what, "breath_mode") == 0)
        *value = fmpm_audio.controller.mode;
    else if (strcmp(what, "breath_lock") == 0)
        *value = fmpm_audio.controller.breath_lock;
    else if (strcmp(what, "lip_lock") == 0)
        *value = fmpm_audio.controller.lip_lock;
    else if (strcmp(what, "receive_sysex") == 0)
        *value = fmpm_audio.controller.receive_sysex;
    else if (strcmp(what, "device_number") == 0)
        *value = fmpm_audio.controller.device;
    else if (strcmp(what, "midi_thru") == 0)
        *value = fmpm_audio.controller.thru;
    else if (strcmp(what, "note_filter") == 0)
        *value = fmpm_audio.controller.note_filter;
    else if (strcmp(what, "editor_destination") == 0)
        *value = fmpm_editor.dest_bank;
    else if (strcmp(what, "editor_slot") == 0)
        *value = fmpm_editor.slot;
    else if (strcmp(what, "editor_group") == 0)
        *value = fmpm_editor.group;
    else if (strcmp(what, "editor_phase") == 0)
        *value = fmpm_editor.phase;
    else if (strcmp(what, "custom_extended") == 0)
        *value = fmpm_custom_extended;
    else if (strcmp(what, "name_first") == 0)
        *value = fmpm_display.name[0];
    else if (strcmp(what, "filter_offset") == 0)
        *value = fmpm_voice.performance.preset.part[0x18] - 64;
#if FMPM_FACTORY_REVERB || FMPM_FACTORY_EQ
    else if (strcmp(what, "editor_fx_profile") == 0)
        *value = fmpm_editor.effect_profile;
#endif
    else if (strcmp(what, "editor_curve_point") == 0)
        *value = fmpm_editor.curve_point;
    else if (strcmp(what, "editor_curve_lane") == 0)
        *value = fmpm_editor.curve_lane;
    else if (strcmp(what, "editor_value") == 0) {
        if (fmpm_editor.phase == VOICE_EDITOR_FIELDS && fmpm_editor.group == EDIT_CURVES) {
            struct fmpm_curve_edit view = {0};
            fmpm_editor_curve(0, 0, &view);
            *value = view.value;
            return view.lanes != 0;
        }
        const struct fmpm_editor_parameter *parameter = &fmpm_editor_parameters[fmpm_editor.field];
        const uint8_t *raw = fmpm_editor.phase == VOICE_EDITOR_FIELDS ? fmpm_editor_value(parameter) : NULL;
        if (!raw)
            return 0;
        *value = fmpm_editor_number(parameter, raw);
    } else if (strcmp(what, "bank") == 0)
        *value = fmpm_display.bank;
#if FMPM_DEMO_PLAYBACK
    else if (strcmp(what, "demo_playing") == 0)
        *value = fmpm_display.demo_playing;
    else if (strcmp(what, "demo_index") == 0)
        *value = fmpm_ui.demo_index;
#endif
    else if (strcmp(what, "program") == 0)
        *value = fmpm_display.program;
    else if (strcmp(what, "custom_slots") == 0) {
        *value = 0;
        for (unsigned slot = 0; slot < FMPM_CUSTOM_SLOTS; ++slot)
            *value |= fmpm_custom_slots[slot] ? 1 << slot : 0;
    } else if (strcmp(what, "custom_save") == 0)
        *value = fmpm_ui.custom_result;
    else if (strcmp(what, "note") == 0)
        *value = fmpm_display.note;
    else if (strcmp(what, "breath") == 0)
        *value = fmpm_display.breath;
    else if (strcmp(what, "breath_cc") == 0)
        *value = fmpm_audio.breath_input == FMPM_BREATH_CC2 ? BREATH_CC :
                 fmpm_audio.breath_input == FMPM_BREATH_CC11 ? EXPRESSION_CC : 0;
    else if (strcmp(what, "breath_curve") == 0)
        *value = fmpm_audio.breath_curve;
    else if (strcmp(what, "octave") == 0)
        *value = fmpm_audio.octave;
    else if (strcmp(what, "setup_save") == 0)
        *value = fmpm_ui.save_result;
    else if (strcmp(what, "expression") == 0)
        *value = fmpm_voice.performance.sources[EXPRESSION_CC];
    else if (strcmp(what, "channel_pressure") == 0)
        *value = fmpm_voice.performance.sources[FMPM_SOURCE_CHANNEL_PRESSURE];
    else if (strcmp(what, "hold") == 0)
        *value = fmpm_voice.performance.sources[64];
    else if (strcmp(what, "cc1") == 0)
        *value = fmpm_voice.performance.sources[1];
    else if (strcmp(what, "cc4") == 0)
        *value = fmpm_voice.performance.sources[4];
    else if (strcmp(what, "cc13") == 0)
        *value = fmpm_voice.performance.sources[13];
    else if (strcmp(what, "cc16") == 0)
        *value = fmpm_voice.performance.sources[16];
    else if (strcmp(what, "wx_expand") == 0)
        *value = fmpm_audio.wx_expand;
    else if (strcmp(what, "pitch_bend") == 0)
        *value = (fmpm_voice.performance.sources[98] << 7) | fmpm_voice.performance.sources[99];
    else if (strcmp(what, "velocity") == 0)
        *value = fmpm_voice.performance.sources[97];
#ifdef APP_TOUCH
    else if (strcmp(what, "raw_velocity") == 0)
        *value = fmpm_voice.performance.velocity;
#endif
    else if (strcmp(what, "channel") == 0)
        *value = fmpm_display.channel;
    else if (strcmp(what, "engine_failed") == 0)
        *value = fmpm_display.failed;
    else if (strcmp(what, "bend_up") == 0)
        *value = fmpm_voice.performance.preset.part[0x23] - 64;
    else if (strcmp(what, "bend_down") == 0)
        *value = fmpm_voice.performance.preset.part[0x68] - 64;
    else if (strcmp(what, "glide_time") == 0)
        *value = fmpm_voice.performance.preset.part[0x61];
    else if (strcmp(what, "event_key") == 0)
        *value = fmpm_voice.control.event_key;
    else if (strcmp(what, "note_fine") == 0)
        *value = fmpm_voice.control.pitch_base.fine;
    else if (strcmp(what, "portamento") == 0)
        *value = fmpm_voice.control.portamento;
    else if (strcmp(what, "child_glide_time") == 0)
        *value = fmpm_voice.control.child.time;
    else if (strcmp(what, "child_glide_active") == 0)
        *value = fmpm_voice.control.child.active;
    else if (strcmp(what, "child_glide_rate") == 0)
        *value = fmpm_voice.control.child.rate;
    else if (strcmp(what, "delay_lane") == 0)
        *value = fmpm_voice.control.lane;
    else if (strcmp(what, "gate") == 0)
        *value = fmpm_voice.control.gate;
    else
        return 0;
    return 1;
}
#endif

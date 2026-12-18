#include "performance.h"

#include "fixed.h"
#include "memory.h"

enum { NO_NOTE = 128 };
enum { RPN_RECEIVE = 0x2f, NRPN_RECEIVE = 0x30, BEND_UP = 0x23, BEND_DOWN = 0x68 };
enum { NOTE_SHIFT = 0x08, PART_DETUNE = 0x09, NOTE_LOW = 0x0f, NOTE_HIGH = 0x10 };
enum { HOLD = 64 };
enum { PORTAMENTO_RECEIVE = 0x36, SOFT_PEDAL_RECEIVE = 0x38, SOFT_PEDAL = 67 };
enum { VOLUME_RECEIVE = 0x32, PAN_RECEIVE = 0x33,
       CC66_RECEIVE = 0x37 };
enum { PARAMETER_NONE, PARAMETER_RPN, PARAMETER_NRPN };
enum { MISC_PRESSURE_SOURCE = 0x03, MISC_ABSORPTION_DEPTH = 0x16,
       MISC_SCALE_START = 0x17, MISC_SCALE_END = 0x1a };

static const uint8_t initial_sources[128] = {
    [2] = 127, [4] = 127, [7] = 100, [10] = 64, [11] = 127, [13] = 64,
    [71] = 64, [72] = 64, [73] = 64, [74] = 64, [91] = 40, [98] = 64,
};

const struct fmpm_internal_voice *fmpm_performance_internal(const struct fmpm_performance *state, unsigned slot,
                                                            struct fmpm_internal_voice *factory)
{
    if (!state->internal_groups || slot >= FMPM_INTERNAL_SLOTS)
        return NULL;
    const struct fmpm_internal_voice *group = state->internal_groups[slot / FMPM_INTERNAL_GROUP_SIZE];
    if (group) {
        const struct fmpm_internal_voice *voice = &group[slot % FMPM_INTERNAL_GROUP_SIZE];
        if ((voice->version == FMPM_INTERNAL_VERSION || voice->version == FMPM_INTERNAL_NATIVE_VERSION) &&
            fmpm_internal_reference(voice->bank, voice->program))
            return voice;
    }
    if (!state->internal_factory)
        return NULL;
    fmpm_internal_factory_read(state->internal_factory, slot, factory->common);
    factory->bank = factory->common[FMPM_INTERNAL_NATIVE_REF];
    factory->program = factory->common[FMPM_INTERNAL_NATIVE_REF + 1];
    factory->version = FMPM_INTERNAL_NATIVE_VERSION;
    return factory;
}

int fmpm_factory_custom_program(unsigned slot)
{
    /* H8 Factory Set routine 002074 copies these Preset 1 programs.
     * The table at ROM 04941C is outside the replaceable voice banks. */
    static const uint8_t program[FMPM_CUSTOM_SLOTS] = {66, 65, 63, 68, 64, 69};
    return slot < FMPM_CUSTOM_SLOTS ? program[slot] : -1;
}

bool fmpm_custom_model_available(const struct fmpm_performance *state, unsigned program)
{
    return program < FMPM_CUSTOM_SLOTS &&
           (state->factory_custom || (state->custom_voices && state->custom_voices[program]));
}

const uint8_t *fmpm_performance_voice_record(struct fmpm_performance *state, unsigned bank, unsigned program,
                                             uint8_t scratch[FMPM_PATCH_GROUP_BYTES])
{
    if (bank == FMPM_CUSTOM_BANK) {
        if (!fmpm_custom_model_available(state, program))
            return NULL;
        if (state->custom_voices && state->custom_voices[program])
            return state->custom_voices[program];
        bank = 0;
        program = (unsigned)fmpm_factory_custom_program(program);
    }
    return state->patch_cache
        ? fmpm_patch_read_cached(state->bank_data, state->bank_size, bank, program, state->patch_cache)
        : fmpm_patch_read(state->bank_data, state->bank_size, bank, program, scratch);
}

struct fmpm_event fmpm_performance_select(struct fmpm_performance *state,
                                         unsigned bank, unsigned program,
                                         uint8_t scratch[FMPM_PATCH_GROUP_BYTES])
{
    struct fmpm_internal_voice overlay;
    const struct fmpm_internal_voice *internal = NULL;
    unsigned source_bank = bank, source_program = program;
    if (bank == FMPM_INTERNAL_BANK) {
        if (!state->internal_groups || program >= FMPM_INTERNAL_SLOTS)
            return (struct fmpm_event){.type = FMPM_INVALID_PATCH};
        internal = fmpm_performance_internal(state, program, &overlay);
        source_bank = internal ? internal->bank : 1;
        source_program = internal ? internal->program : program;
    }
    const uint8_t *record = fmpm_performance_voice_record(state, source_bank, source_program, scratch);
    if (!record)
        return (struct fmpm_event){.type = FMPM_INVALID_PATCH};
    if (internal && internal->version == FMPM_INTERNAL_NATIVE_VERSION) {
        fmpm_internal_materialize(&overlay, internal, record, state->tables);
        internal = &overlay;
    }
    uint8_t part[sizeof(state->preset.part)], effects[sizeof(state->preset.effects)];
    if (state->xg_mode) {
        memcpy(part, state->preset.part, sizeof(part));
        memcpy(effects, state->preset.effects, sizeof(effects));
    }
    if (fmpm_preset_load_parts(&state->preset, state->tables, internal ? internal->common : record,
                                          record + FMPM_PATCH_COMMON_BYTES,
                                          internal ? internal->controls : NULL) != 0)
        return (struct fmpm_event){.type = FMPM_INVALID_PATCH};

    /* The ROM's patch load at 022760 clears the note allocator via 01F66E. */
    memset(state->held, 0, sizeof(state->held));
    /* VOICE recall restores the edit offsets that are absent from factory records. */
    const uint8_t *defaults = state->tables->part_defaults;
    memcpy(state->preset.part + 0x15, defaults + 0x15, 8);
    memcpy(state->preset.part + 0x62, defaults + 0x62, 4);
    memcpy(state->preset.part + 0x69, defaults + 0x69, 3);
    /* Factory recall resets key scaling and retains the controller pairs. */
    memcpy(state->preset.extra + MISC_SCALE_START, state->tables->extra_defaults + MISC_SCALE_START,
           MISC_SCALE_END - MISC_SCALE_START + 1);
    if (state->xg_mode) {
        memcpy(state->preset.part, part, sizeof(part));
        memcpy(state->preset.effects, effects, sizeof(effects));
    } else if (internal) {
        fmpm_voice_overrides_apply(&state->preset, &internal->overrides);
        state->overrides_active = true;
    } else if (source_bank == FMPM_CUSTOM_BANK && (state->custom_edit_mask & (1u << source_program))) {
        struct fmpm_voice_overrides edit;
        memcpy(&edit, record + FMPM_PATCH_BYTES, FMPM_LEGACY_OVERRIDE_BYTES);
        edit.model_options = state->custom_model_options_mask & (1u << source_program)
            ? record[FMPM_CUSTOM_LEGACY_EDIT_BYTES] : 0;
        fmpm_voice_overrides_apply(&state->preset, &edit);
        state->overrides_active = true;
    } else if (state->overrides_active) {
        /* An edited voice's controller assignments belong to that voice. */
        memcpy(state->preset.part + 0x29, defaults + 0x29, sizeof(((struct fmpm_voice_overrides *)0)->receive));
        memcpy(state->preset.extra + MISC_PRESSURE_SOURCE, state->tables->extra_defaults + MISC_PRESSURE_SOURCE,
               MISC_ABSORPTION_DEPTH - MISC_PRESSURE_SOURCE + 1);
        state->overrides_active = false;
    }
    state->active_note = NO_NOTE;
    state->note_pan = 64;
    state->bank = (uint8_t)bank;
    state->program = (uint8_t)program;
    state->preset.part[1] = 33;
    state->preset.part[2] = (uint8_t)fmpm_midi_bank_lsb(bank);
    state->preset.extra[27] = state->bank;
    state->preset.part[3] = state->preset.extra[28] = state->program;
    return (struct fmpm_event){.type = FMPM_PATCH};
}

int fmpm_performance_init(struct fmpm_performance *state,
                          const struct fmpm_preset_tables *tables,
                          const uint8_t *bank_data, size_t bank_size,
                          uint8_t scratch[FMPM_PATCH_GROUP_BYTES])
{
    memset(state, 0, sizeof(*state));
    state->tables = tables;
    state->master_volume = 127;
    state->bank_data = bank_data;
    state->bank_size = bank_size;
    state->active_note = NO_NOTE;
    state->note_pan = 64;
    state->rpn[0] = state->rpn[1] = 127;
    memcpy(state->sources, initial_sources, sizeof(state->sources));
    fmpm_preset_init(&state->preset, tables);
    const uint8_t *record = fmpm_performance_voice_record(state, 0, 0, scratch);
    return record ? fmpm_preset_load(&state->preset, tables, record) : -1;
}

void fmpm_performance_cache_patches(struct fmpm_performance *state, struct fmpm_patch_cache *cache)
{
    cache->group = 0;
    state->patch_cache = cache;
}

static uint8_t highest_held(const uint32_t held[4])
{
    for (unsigned i = 4; i != 0; --i) {
        uint32_t bits = held[i - 1];
        if (bits != 0) {
            unsigned bit = 0;
            while ((bits >>= 1) != 0)
                ++bit;
            return (uint8_t)((i - 1) * 32 + bit);
        }
    }
    return NO_NOTE;
}

static int note_detune(struct fmpm_performance *state, uint8_t midi_key)
{
    const uint8_t *part = state->preset.part;
    /* 020b5c uses the part-shifted byte before RPN coarse tuning and voice transpose. */
    uint8_t key = (uint8_t)(midi_key + fmpm_offset(part[8]));
    int scale_cents = fmpm_offset(part[0x3a + key % 12]);
    int part_detune = (part[9] & 15) * 16 + (part[10] & 15) - 128;
    /* In 020B5C Yamaha combines master and scale tuning before rounding. */
    int detune = state->fine_tuning + part_detune / 2 + (scale_cents * 10 + state->master_tuning) * 16 / 125;

    /* 020c6c draws for pan and pitch even when the voice has no pitch variation. */
    uint32_t random = state->note_random * UINT32_C(0x41c64e6d) + UINT32_C(0x3039);
    state->note_pan = (uint8_t)((random >> 16) & 127u);
    state->note_random = random * UINT32_C(0x41c64e6d) + UINT32_C(0x3039);

    unsigned amount = state->preset.element[0x41] & 127;
    if (amount == 0)
        return detune;

    int16_t scale = fmpm_narrow((20 * (int)amount - 10) * (130 - key));
    int width = fmpm_floor_shift(scale, 7) + 1;
    /* 020c82 maps the two halves of the draw to -128..-1 and 1..128. */
    int draw = (int)((state->note_random >> 16) & 255u);
    int sample = draw + (draw >> 7) - 128;
    return detune + fmpm_floor_shift(fmpm_narrow(width * sample), 8);
}

static bool key_held(const uint32_t notes[4], unsigned key)
{
    return key < NO_NOTE && (notes[key / 32] & (UINT32_C(1) << (key % 32))) != 0;
}

static uint8_t fallback_note(const uint32_t held[4], uint8_t released)
{
    uint8_t highest = highest_held(held);
    if (highest == NO_NOTE)
        return NO_NOTE;
    /* 01ff2e returns the lowest held key only if the release was below it. */
    unsigned lowest = 0;
    while (!key_held(held, lowest))
        ++lowest;
    return released < lowest ? (uint8_t)lowest : highest;
}

uint8_t fmpm_part_velocity(const struct fmpm_preset *preset, uint8_t velocity)
{
    /* H8 020A94 clamps sounding note velocities to 1–127. */
    int scaled = (int)velocity * preset->part[0x0c] / 64;
    int offset = 2 * ((int)preset->part[0x0d] - 64);
    return (uint8_t)fmpm_clamp(scaled + offset, 1, 127);
}

uint8_t fmpm_scaled_breath(uint8_t level, uint8_t depth, uint8_t offset)
{
    /* H8 005daa: depth 64 is unity, offset 64 is neutral. */
    return (uint8_t)fmpm_clamp((int)level * depth / 64 + 2 * ((int)offset - 64), 0, 127);
}

uint8_t fmpm_velocity_breath(uint8_t velocity)
{
    return fmpm_scaled_breath(velocity, 48, 80);
}

bool fmpm_expression_is_breath(const struct fmpm_preset *preset)
{
    /* H8 0206CC mirrors CC11 into CC2 when Expression Mode is BC. */
    return preset->part[FMPM_RECEIVE_EXPRESSION] != 0 && preset->element[0x0a] == 0;
}

static struct fmpm_event select_held_note(struct fmpm_performance *state, uint8_t previous,
                                         bool new_phrase, bool velocity_breath)
{
    uint8_t active = state->active_note;
    if (active == NO_NOTE)
        return (struct fmpm_event){.type = FMPM_RELEASE};
    uint8_t event_key;
    int shift = state->coarse_tuning + state->system_transpose;
    int model_key = fmpm_preset_note_keys(&state->preset, active, (int8_t)shift, &event_key);
    if (model_key < 0)
        return (struct fmpm_event){.type = FMPM_RELEASE};
    /* 01fcda disables Fingered portamento on the first note of a phrase. */
    bool portamento = state->preset.part[0x60] != 0 && (!new_phrase || state->preset.header[0x0d] != 1);
    state->sources[97] = fmpm_part_velocity(&state->preset, state->velocity);
    if (velocity_breath && state->breath_mode == FMPM_BREATH_WIND)
        state->sources[2] = fmpm_velocity_breath(state->sources[97]);
    return (struct fmpm_event){
        .type = FMPM_NOTE, .midi_key = active,
        .event_key = event_key, .detune = (int16_t)note_detune(state, active),
        .model_key = (uint8_t)model_key, .velocity = state->sources[97],
        /* The engine at 02A0B0 still sees a live gate when Hold 1 retains the last note. */
        .retrigger = previous == NO_NOTE || !portamento || state->preset.part[5] == 1,
        .portamento = portamento,
    };
}

static struct fmpm_event note(struct fmpm_performance *state, uint8_t key, uint8_t velocity, bool velocity_breath)
{
    uint32_t mask = UINT32_C(1) << (key % 32);
    uint8_t previous = state->active_note;
    if (velocity != 0) {
        bool new_phrase = !key_held(state->held, previous);
        state->held[key / 32] |= mask;
        uint8_t assign = state->preset.header[0x0a];
        if (!new_phrase && ((assign == 0 && key > previous) || (assign == 1 && key < previous)))
            return (struct fmpm_event){0};
        state->velocity = velocity;
        state->active_note = key;
        if (state->breath_mode != FMPM_BREATH_WIND) {
            state->sources[2] = fmpm_scaled_breath(fmpm_part_velocity(&state->preset, velocity),
                                                   state->breath_velocity_depth, state->breath_velocity_offset);
            if (state->breath_mode == FMPM_BREATH_TOUCH)
                ++state->touch_generation;
        }
        return select_held_note(state, previous, new_phrase, velocity_breath);
    }
    if (!key_held(state->held, key))
        return (struct fmpm_event){0};
    state->held[key / 32] &= ~mask;
    if (key != previous)
        return (struct fmpm_event){0};
    /* The original Poly flag suppresses note-off fallback at 01fe12. */
    uint8_t next = state->preset.part[5] == 1 ? NO_NOTE : fallback_note(state->held, key);
    /* 01fe16 remembers only the last sounding key when the pedal is down. */
    if (next == NO_NOTE && state->sources[HOLD] >= 64)
        return (struct fmpm_event){0};
    state->active_note = next;
    return select_held_note(state, previous, false, velocity_breath);
}

struct fmpm_event fmpm_performance_keyboard_note(struct fmpm_performance *state, uint8_t key, uint8_t velocity,
                                                bool velocity_breath)
{
    if (key > 127 || velocity > 127)
        return (struct fmpm_event){0};
    return note(state, key, velocity, velocity_breath);
}

struct fmpm_event fmpm_performance_discard_notes(struct fmpm_performance *state,
                                                const uint32_t notes[4])
{
    for (unsigned i = 0; i < 4; ++i)
        state->held[i] &= ~notes[i];
    uint8_t previous = state->active_note;
    if (!key_held(notes, previous))
        return (struct fmpm_event){0};
    state->active_note = fallback_note(state->held, previous);
    return select_held_note(state, previous, false, false);
}

static bool release_pedal_note(struct fmpm_performance *state)
{
    if (state->active_note == NO_NOTE || key_held(state->held, state->active_note))
        return false;
    state->active_note = NO_NOTE;
    return true;
}

static struct fmpm_event release_all(struct fmpm_performance *state, bool immediate)
{
    bool active = state->active_note != NO_NOTE;
    memset(state->held, 0, sizeof(state->held));
    if (!immediate && state->sources[HOLD] >= 64)
        return (struct fmpm_event){0};
    state->active_note = NO_NOTE;
    if (immediate)
        return (struct fmpm_event){.type = FMPM_SILENCE};
    return (struct fmpm_event){.type = active ? FMPM_RELEASE : FMPM_NONE};
}

enum fmpm_channel_action fmpm_channel_mode_action(const struct fmpm_performance *state,
                                                  uint8_t controller, uint8_t value)
{
    if (value != 0)
        return FMPM_CHANNEL_UNCHANGED;
    switch (controller) {
    case 120:
        return FMPM_CHANNEL_SILENCE;
    case 123: case 124: case 125:
        return FMPM_CHANNEL_RELEASE;
    case 126: case 127:
        /* The H8 part setter calls All Sound Off only when the mode changes.
         * That handler still checks the original CC value at 020AE6. */
        return state->preset.part[5] != controller - 126 ? FMPM_CHANNEL_SILENCE : FMPM_CHANNEL_UNCHANGED;
    default:
        return FMPM_CHANNEL_UNCHANGED;
    }
}

static struct fmpm_event update_source(struct fmpm_performance *state, uint8_t index, uint8_t value)
{
    fmpm_performance_set_source(state, index, value);
    return (struct fmpm_event){.type = FMPM_CONTROL, .source = index, .value = value};
}

static unsigned part_edit_offset(uint8_t address)
{
    if (address == NOTE_SHIFT || address == PART_DETUNE ||
        (address >= 0x0b && address <= 0x14))
        return address;
    if ((address >= 0x15 && address <= 0x21) || (address >= 0x23 && address <= 0x27))
        return address;
    if ((address >= 0x41 && address <= 0x51) || (address >= 0x59 && address <= 0x5e) ||
        (address >= 0x67 && address <= 0x6c))
        return address - 7u;
    return address >= 0x70 && address <= 0x73 ? address - 8u : 0;
}

enum element_edit_kind { ELEMENT_EDIT_NONE, ELEMENT_EDIT_SOURCE, ELEMENT_EDIT_DEPTH,
                         ELEMENT_EDIT_CURVE, ELEMENT_EDIT_MODE };

static enum element_edit_kind element_edit_kind(uint8_t address)
{
    static const uint8_t kinds[] = {
#define CONTROL(address) [address] = ELEMENT_EDIT_SOURCE, [address + 1] = ELEMENT_EDIT_DEPTH, \
                         [address + 3] = ELEMENT_EDIT_CURVE
        CONTROL(0x0b), CONTROL(0x0f), CONTROL(0x13),
        [0x17] = ELEMENT_EDIT_SOURCE, [0x18] = ELEMENT_EDIT_DEPTH,
        [0x1a] = ELEMENT_EDIT_DEPTH, [0x1c] = ELEMENT_EDIT_MODE,
        CONTROL(0x1d), CONTROL(0x21), CONTROL(0x25), CONTROL(0x29),
        CONTROL(0x2d), CONTROL(0x31), CONTROL(0x35), CONTROL(0x39),
#undef CONTROL
    };
    return address < sizeof(kinds) ? (enum element_edit_kind)kinds[address] : ELEMENT_EDIT_NONE;
}

bool fmpm_voice_edit_message(const uint8_t *frame, size_t size, struct fmpm_voice_edit *edit)
{
    if ((size != 9 && size != 10) || frame[0] != 0xf0 || frame[1] != 0x43 ||
        (frame[2] & 0xf0) != 0x10 || frame[3] != 0x57 ||
        frame[5] != 0 || frame[size - 1] != 0xf7 || frame[7] > 127)
        return false;
    uint8_t group, address = frame[6], value = frame[7];
    if (frame[4] == 0x08) {
        group = FMPM_VOICE_EDIT_PART;
        if ((size == 10) != (address == PART_DETUNE) || !part_edit_offset(address))
            return false;
        if (address == PART_DETUNE) {
            if (frame[8] > 127)
                return false;
            value = (uint8_t)((value & 15u) * 16u + (frame[8] & 15u));
        }
    } else if (frame[4] == 0x09) {
        group = FMPM_VOICE_EDIT_MISC;
        if (size != 9 || address < MISC_PRESSURE_SOURCE || address > MISC_SCALE_END)
            return false;
    } else if (frame[4] == 0x20) {
        group = FMPM_VOICE_EDIT_ELEMENT;
        enum element_edit_kind kind = element_edit_kind(address);
        if (kind == ELEMENT_EDIT_NONE || (size == 10) != (kind == ELEMENT_EDIT_DEPTH))
            return false;
        if (kind == ELEMENT_EDIT_DEPTH) {
            if (frame[8] > 127)
                return false;
            value = (uint8_t)((value & 1u) * 128u + frame[8]);
        }
    } else {
        return false;
    }
    *edit = (struct fmpm_voice_edit){group, address, value};
    return true;
}

static bool edit_element(struct fmpm_preset *preset, uint8_t address, uint8_t value)
{
    switch (element_edit_kind(address)) {
    case ELEMENT_EDIT_SOURCE:
        if (value > 98)
            value = 98;
        break;
    case ELEMENT_EDIT_DEPTH:
        /* H8 clamps the stored signed byte to −127 through +127. */
        if (value == 128)
            value = 129;
        preset->element[address] = value >> 7;
        preset->element[address + 1] = value & 127;
        return true;
    case ELEMENT_EDIT_CURVE:
        value = (uint8_t)(fmpm_clamp(fmpm_signed7(value), -16, 16) & 127);
        break;
    case ELEMENT_EDIT_MODE:
        value = value != 0;
        break;
    default:
        return false;
    }
    preset->element[address] = value;
    return true;
}

bool fmpm_performance_voice_edit(struct fmpm_performance *state, struct fmpm_voice_edit edit)
{
    if (edit.group == FMPM_VOICE_EDIT_ELEMENT)
        return edit_element(&state->preset, edit.address, edit.value);
    uint8_t *part = state->preset.part;
    if (edit.group == FMPM_VOICE_EDIT_PART && edit.address == PART_DETUNE) {
        part[PART_DETUNE] = edit.value >> 4;
        part[PART_DETUNE + 1] = edit.value & 15u;
        return true;
    }
    if (edit.value > 127)
        return false;
    if (edit.group == FMPM_VOICE_EDIT_MISC) {
        if (edit.address < MISC_PRESSURE_SOURCE || edit.address > MISC_SCALE_END)
            return false;
        uint8_t value = edit.value;
        if (edit.address <= MISC_ABSORPTION_DEPTH && (edit.address & 1) && value > 98)
            value = 98;
        state->preset.extra[edit.address] = value;
        return true;
    }
    if (edit.group != FMPM_VOICE_EDIT_PART)
        return false;
    unsigned offset = part_edit_offset(edit.address);
    uint8_t value = edit.value;
    if (!offset)
        return false;
    if (offset == NOTE_SHIFT || offset == 0x1d || offset == 0x46 || offset == 0x53 ||
        offset == BEND_UP || offset == BEND_DOWN)
        value = (uint8_t)fmpm_clamp(value, 40, 88);
    if (offset == 0x52 && value > 95)
        value = 95;
    if (offset == 0x60)
        value = value != 0;
    part[offset] = value;
    /* Yamaha moves the opposite limit when the edited endpoint crosses it. */
    if (offset == NOTE_LOW && value > part[NOTE_HIGH])
        part[NOTE_HIGH] = value;
    if (offset == NOTE_HIGH && value < part[NOTE_LOW])
        part[NOTE_LOW] = value;
    if (offset == BEND_UP)
        part[BEND_DOWN] = 128u - value;
    return true;
}

static void registered_parameter(struct fmpm_performance *state, uint8_t command, uint8_t value)
{
    if (state->parameter_kind != PARAMETER_RPN || state->rpn[1] != 0 || state->preset.part[RPN_RECEIVE] == 0)
        return;
    bool absolute = command == 6;
    int step = command == 96 ? 1 : -1;

    switch (state->rpn[0]) {
    case 0: {
        /* 0239f4 uses the upper range as the basis for the step. */
        int up = fmpm_offset(state->preset.part[BEND_UP]);
        int range = fmpm_clamp(absolute ? value : (up < 0 ? 0 : up + step), 0, 24);
        /* The part setter at 01bd6c mirrors the new upper range. */
        state->preset.part[BEND_UP] = (uint8_t)(64 + range);
        state->preset.part[BEND_DOWN] = (uint8_t)(64 - range);
        break;
    }
    case 1:
        /* 023806 uses the MSB only. The step path has its own upper bound. */
        state->fine_tuning = (int8_t)(absolute ? 2 * (value - 64) :
                                     fmpm_clamp(state->fine_tuning + step, -128, 123));
        break;
    case 2:
        state->coarse_tuning = (int8_t)fmpm_clamp(absolute ? value - 64 :
                                                state->coarse_tuning + step, -24, 24);
        break;
    }
}

static uint8_t nonregistered_parameter(struct fmpm_performance *state, uint8_t value)
{
    /* 023840 writes one signed offset (encoded as 0..127 in the part). */
    static const uint8_t offsets[128] = {
        [0x08] = 0x15, [0x09] = 0x16, [0x0a] = 0x17,
        [0x20] = 0x18, [0x21] = 0x19, [0x22] = 0x69,
        [0x30] = 0x6a, [0x31] = 0x6b, [0x63] = 0x1a, [0x64] = 0x1b, [0x66] = 0x1c,
    };
    if (state->parameter_kind != PARAMETER_NRPN || state->nrpn[1] != 1 ||
        state->preset.part[NRPN_RECEIVE] == 0)
        return 0;
    uint8_t offset = offsets[state->nrpn[0]];
    if (offset != 0)
        state->preset.part[offset] = value;
    return offset;
}

struct fmpm_event fmpm_performance_control_change(struct fmpm_performance *state, uint8_t index, uint8_t value)
{
    /* Yamaha 0496ae: CC121 leaves bank, mixer and filter settings intact. */
    static const uint8_t reset_sources[] = {1, 2, 4, 11, 13, 64, 65, 67, 94, 96, 97, 98};
    static const uint8_t part_offsets[96] = {
        [5] = 0x61, [7] = 0x0b, [71] = 0x19, [72] = 0x1c, [73] = 0x1a, [74] = 0x18,
        [91] = 0x13, [93] = 0x12, [94] = 0x14,
    };

    if (index >= 120 && index != 121) {
        enum fmpm_channel_action action = fmpm_channel_mode_action(state, index, value);
        if ((index == 126 && value <= 16) || (index == 127 && value == 0))
            state->preset.part[5] = index - 126;
        if (action != FMPM_CHANNEL_UNCHANGED)
            return release_all(state, action == FMPM_CHANNEL_SILENCE);
        return (struct fmpm_event){0};
    }
    if (index == 121 && value == 0) {
        uint8_t breath = state->sources[2];
        for (size_t i = 0; i < sizeof(reset_sources); ++i)
            state->sources[reset_sources[i]] = initial_sources[reset_sources[i]];
        if (state->breath_mode != FMPM_BREATH_WIND)
            state->sources[2] = breath;
        state->preset.part[0x60] = 0;
        state->rpn[0] = state->rpn[1] = 127;
        state->rpn_seen = 0;
        /* 023716 clears the RPN selection and preserves the NRPN selector. */
        if (state->parameter_kind == PARAMETER_RPN)
            state->parameter_kind = PARAMETER_NONE;
        return (struct fmpm_event){.type = FMPM_RESET_CONTROLS, .release = release_pedal_note(state)};
    }
    if (((index == 0 || index == 32) && state->preset.part[FMPM_RECEIVE_BANK] == 0) ||
        (index == 1 && state->preset.part[FMPM_RECEIVE_MODULATION] == 0) ||
        (index == 65 && state->preset.part[PORTAMENTO_RECEIVE] == 0) ||
        (index == 66 && state->preset.part[CC66_RECEIVE] == 0) ||
        (index == SOFT_PEDAL && state->preset.part[SOFT_PEDAL_RECEIVE] == 0))
        return (struct fmpm_event){0};
    switch (index) {
    case 6: {
        struct fmpm_event event = update_source(state, index, value);
        registered_parameter(state, index, value);
        event.part_parameter = nonregistered_parameter(state, value);
        return event;
    }
    case 7:
        if (state->preset.part[VOLUME_RECEIVE] == 0)
            return (struct fmpm_event){0};
        break;
    case 10:
        if (state->preset.part[PAN_RECEIVE] == 0)
            return (struct fmpm_event){0};
        /* 02068e stores 0 and 1 as hard left. Part value 0 is Random pan. */
        state->preset.part[0x0e] = value == 0 ? 1 : value;
        return update_source(state, index, value);
    case 11:
        if (state->preset.part[FMPM_RECEIVE_EXPRESSION] == 0)
            return (struct fmpm_event){0};
        break;
    case HOLD: {
        if (state->preset.part[FMPM_RECEIVE_HOLD] == 0)
            return (struct fmpm_event){0};
        struct fmpm_event event = update_source(state, index, value);
        if (value < 64 && release_pedal_note(state))
            event.type = FMPM_RELEASE;
        return event;
    }
    case 96: case 97:
        registered_parameter(state, index, value);
        return (struct fmpm_event){0};
    case 98: case 99:
        if (state->preset.part[NRPN_RECEIVE] != 0) {
            unsigned byte = index - 98;
            state->nrpn[byte] = value;
            state->nrpn_seen |= 1u << byte;
            if (state->nrpn_seen == 3)
                state->parameter_kind = PARAMETER_NRPN;
        }
        return (struct fmpm_event){0};
    case 100: case 101:
        if (state->preset.part[RPN_RECEIVE] != 0) {
            unsigned byte = index - 100;
            state->rpn[byte] = value;
            state->rpn_seen |= 1u << byte;
            if (state->rpn_seen == 3)
                state->parameter_kind = PARAMETER_RPN;
        }
        return (struct fmpm_event){0};
    default:
        if (index >= 96)
            return (struct fmpm_event){0};
        break;
    }
    struct fmpm_event event = update_source(state, index, value);
    event.part_parameter = part_offsets[index];
    if (event.part_parameter != 0)
        state->preset.part[event.part_parameter] = value;
    if (index == 65)
        state->preset.part[0x60] = value >= 64;
    return event;
}

static struct fmpm_event program_change(struct fmpm_performance *state, uint8_t program,
                                        uint8_t scratch[FMPM_PATCH_GROUP_BYTES])
{
    unsigned msb = state->sources[0], lsb = state->sources[32];
    if (msb == 33 || (msb == 0 && lsb != FMPM_CUSTOM_BANK))
        return fmpm_performance_select(state, fmpm_midi_bank_lsb(lsb), program, scratch);
    if ((msb == 81 || msb == 97) && lsb >= 112 && lsb < 120) {
        unsigned variation = lsb - 112;
        for (unsigned i = 0; i < state->xg_voice_count; ++i) {
            const struct fmpm_xg_voice *voice = &state->xg_voices[i];
            if (voice->program != program)
                continue;
            if (msb == 97 && !(voice->alternate_mask & (1u << variation)))
                break;
            unsigned index = voice->factory[variation];
            struct fmpm_event event = fmpm_performance_select(state, index / 128, index % 128, scratch);
            if (event.type == FMPM_PATCH) {
                state->preset.part[1] = (uint8_t)msb;
                state->preset.part[2] = (uint8_t)lsb;
                state->preset.part[3] = program;
            }
            return event;
        }
    }
    return (struct fmpm_event){.type = FMPM_INVALID_PATCH};
}

struct fmpm_event fmpm_performance_message(struct fmpm_performance *state,
                                          uint8_t status, uint8_t first, uint8_t second,
                                          uint8_t scratch[FMPM_PATCH_GROUP_BYTES])
{
    if ((status & 15) != state->receive_channel || first > 127 || second > 127)
        return (struct fmpm_event){0};

    switch (status & 0xf0) {
    case 0x80:
    case 0x90: {
        uint8_t velocity = (status & 0xf0) == 0x90 ? second : 0;
        if (fmpm_midi_note_allowed(&state->preset, first, velocity))
            return note(state, first, velocity, false);
        break;
    }
    case 0xb0:
        if (state->preset.part[FMPM_RECEIVE_CC] != 0)
            return fmpm_performance_control_change(state, first, second);
        break;
    case 0xc0:
        if (state->preset.part[FMPM_RECEIVE_PROGRAM] != 0)
            return program_change(state, first, scratch);
        break;
    case 0xd0:
        if (state->preset.part[FMPM_RECEIVE_PRESSURE] != 0)
            return update_source(state, FMPM_SOURCE_CHANNEL_PRESSURE, first);
        break;
    case 0xe0:
        if (state->preset.part[FMPM_RECEIVE_BEND] != 0) {
            fmpm_performance_set_bend(state, first, second);
            return (struct fmpm_event){.type = FMPM_CONTROL, .source = FMPM_SOURCE_BEND_MSB, .value = second};
        }
        break;
    default:
        break;
    }
    return (struct fmpm_event){0};
}

struct fmpm_event fmpm_performance_byte(struct fmpm_performance *state,
                                       struct fmpm_midi_parser *parser, uint8_t byte,
                                       uint8_t scratch[FMPM_PATCH_GROUP_BYTES])
{
    if (byte >= 0xf8)
        return (struct fmpm_event){0};
    if (byte >= 0x80) {
        parser->status = byte < 0xf0 ? byte : 0;
        parser->used = 0;
        return (struct fmpm_event){0};
    }
    if (parser->status == 0)
        return (struct fmpm_event){0};

    parser->data[parser->used++] = byte;
    uint8_t kind = parser->status & 0xf0;
    uint8_t length = kind == 0xc0 || kind == 0xd0 ? 1 : 2;
    if (parser->used < length)
        return (struct fmpm_event){0};

    parser->used = 0;
    return fmpm_performance_message(state, parser->status, parser->data[0],
                                    length == 2 ? parser->data[1] : 0, scratch);
}

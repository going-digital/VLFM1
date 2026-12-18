#include "synth.h"

#include "memory.h"

_Static_assert(sizeof(struct fmpm_synth_tables) == 43934, "Packed synth table format");

struct fmpm_synth_assets fmpm_synth_assets(const struct fmpm_synth_tables *tables,
                                          const uint8_t *initial, const uint8_t *post,
                                          const uint8_t *bank, size_t bank_size)
{
    return (struct fmpm_synth_assets){
        .voice = {&tables->presets, &tables->envelopes, &tables->modulation, &tables->voice},
        .coefficients = &tables->coefficients, .pitch = &tables->pitch,
        .lfo = &tables->lfo, .motion = &tables->motion, .resonator = &tables->resonator,
        .initial = initial, .post = post, .bank = bank, .bank_size = bank_size,
    };
}

static void invalidate_derived(struct fmpm_synth_control *state)
{
    state->child.time_valid = false;
    state->child.inputs_valid = false;
    state->motion.valid = 0;
}

static void invalidate_banks(struct fmpm_synth_control *state)
{
    state->voice_bank.valid = 0;
    state->voice_bank.static_curves_valid = false;
    state->voice_bank.reed_curves_valid = false;
    state->voice_bank.cache_static_curves = true;
    state->waveguide_bank.valid = 0;
    state->setup_valid = false;
    state->eq_host_valid = 0;
    state->previous_valid = 0;
    state->previous_lane = 2;
    state->throat_previous = -1;
    state->filter_valid = false;
    invalidate_derived(state);
}

static int deliver(struct fmpm_synth *synth, const struct fmpm_coefficient_write *writes, int count)
{
    return count < 0 ? -1 : fmpm_coefficients_deliver(&synth->dsp, writes, (size_t)count);
}

static int set_word(struct fmpm_synth *synth, uint8_t slot, uint16_t word)
{
    const struct fmpm_coefficient_write write = {slot, word};
    return deliver(synth, &write, 1);
}

static int route(struct fmpm_synth *synth)
{
    const uint8_t *element = synth->performance.preset.element;
    return fmpm_dsp_route(&synth->dsp, element[0x2a1], element[0x2c1]);
}

static int refresh_eq(struct fmpm_synth *synth, bool host)
{
    struct fmpm_synth_control *state = &synth->control;
    for (unsigned band = 0; band < 5; ++band) {
        uint8_t mask = (uint8_t)(1u << band);
        struct fmpm_eq_settings settings = fmpm_eq_settings(&synth->performance.preset, band);
        if ((state->eq_valid & mask) == 0 || memcmp(&settings, &state->eq[band], sizeof(settings)) != 0) {
            state->eq[band] = settings;
            fmpm_eq_generate(synth->assets->coefficients, synth->assets->voice.envelopes,
                             settings, state->eq_words[band]);
            state->eq_valid |= mask;
            state->eq_host_valid &= (uint8_t)~mask;
            state->eq_post_valid &= (uint8_t)~mask;
        }
        if (host) {
            if ((state->eq_host_valid & mask) == 0) {
                struct fmpm_coefficient_write writes[10];
                if (deliver(synth, writes, fmpm_eq_writes(synth->dsp.mode, band, state->eq_words[band], writes)) != 0)
                    return -1;
                state->eq_host_valid |= mask;
            }
        } else if ((state->eq_post_valid & mask) == 0) {
            if (fmpm_dsp_write_eq(&synth->dsp, band, state->eq_words[band]) != 0)
                return -1;
            state->eq_post_valid |= mask;
        }
    }
    return 0;
}

static int setup_coefficients(struct fmpm_synth *synth)
{
    struct fmpm_synth_control *state = &synth->control;
    const struct fmpm_preset *preset = &synth->performance.preset;
    const uint8_t *element = preset->element;
    /* These are the only voice bytes read by fmpm_setup_writes. */
    const uint8_t inputs[] = {element[0x2a0], element[0x2df], element[0x2e0],
                              element[0x2f0], element[0x2f1], element[0x304]};
    if (state->setup_valid && memcmp(state->setup_inputs, inputs, sizeof(inputs)) == 0)
        return 0;
    struct fmpm_coefficient_write writes[FMPM_SETUP_WRITES];
    int count = fmpm_setup_writes(preset, &synth->assets->voice, writes);
    if (count < 0)
        return -1;
    int changed = 0;
    for (int i = 0; i < count; ++i) {
        if (!state->setup_valid || state->setup[i] != writes[i].word) {
            state->setup[i] = writes[i].word;
            writes[changed++] = writes[i];
        }
    }
    if (deliver(synth, writes, changed) != 0) {
        state->setup_valid = false;
        return -1;
    }
    memcpy(state->setup_inputs, inputs, sizeof(inputs));
    state->setup_valid = true;
    return 0;
}

enum voice_reset { RESET_IF_MODE_CHANGED, RELOAD_VOICE, INITIALIZE_VOICE };

float fmpm_transition_step(const struct fmpm_envelope_tables *tables, unsigned value, unsigned maximum)
{
    /* H8 023e7c and 023e94 discard bit 0. Expert Editor CODE 12
     * displays milliseconds as 4000 / (48000 * attenuation). */
    unsigned effective = (value > maximum ? maximum : value) & ~1u;
    float exponent = fmpm_attenuation(tables, effective * 128u) * (12000.0f / (32768.0f * FMPM_SAMPLE_RATE));
    /* Padé approximation of 1 - exp(-exponent), evaluated only on voice load. */
    return exponent / (1.0f + exponent * (0.5f + exponent * (1.0f / 12.0f)));
}

static int configure_voice(struct fmpm_synth *synth, enum voice_reset reset)
{
    int mode = fmpm_preset_mode(&synth->performance.preset);
    if (mode < 0)
        return -1;
    const struct fmpm_preset *preset = &synth->performance.preset;
    bool new_image = reset != RESET_IF_MODE_CHANGED || synth->dsp.mode != (unsigned)mode ||
        synth->dsp.string_resonator || synth->dsp.transition_timing;
    if (new_image) {
        const struct fmpm_synth_assets *assets = synth->assets;
        int status = reset == INITIALIZE_VOICE
            ? fmpm_dsp_reset(&synth->dsp, (unsigned)mode, assets->initial, assets->post)
            : fmpm_dsp_reload(&synth->dsp, (unsigned)mode, assets->initial, assets->post);
        if (status != 0)
            return -1;
    }
    invalidate_banks(&synth->control);
    synth->control.eq_post_valid = 0;
    if (fmpm_coefficients_init(&synth->dsp, synth->assets->coefficients, new_image) != 0 ||
        route(synth) != 0 || refresh_eq(synth, false) != 0)
        return -1;
    if (mode == 0 && (preset->model_options & FMPM_MODEL_RESONATOR)) {
        struct fmpm_string_resonator config;
        fmpm_string_resonator_config(&config, preset->element, &synth->assets->voice, synth->assets->resonator);
        fmpm_dsp_string_resonator(&synth->dsp, &config);
    }
    if (preset->model_options & FMPM_MODEL_TRANSITION_TIMING) {
        const struct fmpm_envelope_tables *tables = synth->assets->voice.envelopes;
        fmpm_dsp_transition_speeds(&synth->dsp, fmpm_transition_step(tables, preset->element[0x46], 96),
                                   fmpm_transition_step(tables, preset->element[0x47], 50));
    }
    return 0;
}

static int start_control(struct fmpm_synth *synth, enum voice_reset reset)
{
    const struct fmpm_preset *preset = &synth->performance.preset;
    const struct fmpm_synth_assets *assets = synth->assets;
    struct fmpm_synth_control *state = &synth->control;
    memset(state, 0, sizeof(*state));
    state->key = state->event_key = 60;
    state->lane = 1;
    state->amplitude_gain = state->modulation.pressure = 127;
    state->pressure.stage = state->amplitude.stage = 3;
    state->motion.throat_period = 32;
    state->pitch_base = fmpm_pitch_base(preset, assets->voice.envelopes, 60, 0);
    if (fmpm_pitch_envelope_init(&state->pitch_envelope, preset, assets->voice.presets,
                                  assets->voice.envelopes, 60, 127) != 0 ||
        fmpm_vibrato_init(&state->vibrato, preset, assets->voice.presets, assets->voice.envelopes, assets->lfo, 60) != 0 ||
        fmpm_envelope_configure(preset, assets->voice.presets, assets->voice.envelopes, 60, 127, true,
                                 &state->pressure_config) != 0 ||
        fmpm_envelope_configure(preset, assets->voice.presets, assets->voice.envelopes, 60, 127, false,
                                 &state->amplitude_config) != 0)
        return -1;
    return configure_voice(synth, reset);
}

int fmpm_synth_init(struct fmpm_synth *synth, const struct fmpm_synth_assets *assets,
                    uint8_t scratch[FMPM_PATCH_GROUP_BYTES])
{
    synth->assets = assets;
    synth->cursor = 0;
    synth->phase = FMPM_SAMPLE_RATE;
    if (fmpm_performance_init(&synth->performance, assets->voice.presets, assets->bank, assets->bank_size, scratch) != 0)
        return -1;
    return start_control(synth, INITIALIZE_VOICE);
}

static int child_coefficients(struct fmpm_synth *synth, int16_t position, int16_t embouchure)
{
    struct fmpm_synth_control *state = &synth->control;
    const struct fmpm_preset *preset = &synth->performance.preset;
    struct fmpm_coefficient_write writes[2];
    uint8_t glide = state->portamento ? preset->part[0x61] : 0;
    return deliver(synth, writes, fmpm_child_writes(&state->child, preset, &synth->assets->voice,
                    state->key, state->pitch_base.fine, position, embouchure, glide, writes));
}

static int motion_coefficients(struct fmpm_synth *synth, uint8_t pressure, bool note_on)
{
    struct fmpm_synth_control *state = &synth->control;
    struct fmpm_coefficient_write writes[7];
    return deliver(synth, writes, fmpm_motion_writes(&state->motion, &synth->performance.preset,
                    &synth->assets->voice, synth->assets->motion, synth->performance.sources,
                    state->key, pressure, state->gate, note_on, writes));
}

static uint8_t pressure_level(struct fmpm_synth *synth)
{
    struct fmpm_synth_control *state = &synth->control;
    return fmpm_pressure_level(&synth->performance.preset, synth->assets->voice.modulation,
                                synth->performance.sources, &state->pressure, &state->pressure_config,
                                state->modulation.pressure);
}

static int primary_delay(struct fmpm_synth *synth, uint8_t pressure, bool idle,
                          struct fmpm_pitch_delay *delay)
{
    const struct fmpm_synth_control *state = &synth->control;
    const struct fmpm_preset *preset = &synth->performance.preset;
    return fmpm_primary_delay(preset, synth->assets->voice.presets, synth->assets->voice.envelopes,
                              synth->assets->pitch, state->key, state->pitch_base,
                              fmpm_sampled_embouchure(preset, state->sources), pressure,
                              idle ? 0 : state->modulation.embouchure,
                              idle ? 0 : state->pitch_modulation.embouchure, delay);
}

static int update_throat(struct fmpm_synth *synth)
{
    if (synth->dsp.mode == 0)
        return 0;
    struct fmpm_synth_control *state = &synth->control;
    state->motion.throat_period = fmpm_throat_period(&synth->performance.preset, &synth->assets->voice,
                                                   state->key, state->pitch_base);
    if (state->motion.throat_period < 0)
        return -1;
    return 0;
}

static int write_throat(struct fmpm_synth *synth)
{
    int32_t period = synth->control.motion.throat_period;
    synth->control.throat_previous = period;
    return set_word(synth, 0x3a, (uint16_t)((period >> 1) & 0x7fff));
}

static int idle(struct fmpm_synth *synth)
{
    struct fmpm_synth_control *state = &synth->control;
    const struct fmpm_preset *preset = &synth->performance.preset;
    const struct fmpm_voice_sources *tables = &synth->assets->voice;
    state->sources = fmpm_read_sources(preset, synth->performance.sources);
    state->pitch_base = fmpm_pitch_base(preset, tables->envelopes, state->key, 0);
    struct fmpm_pitch_delay delay;
    if (primary_delay(synth, 0, true, &delay) != 0 || update_throat(synth) != 0)
        return -1;
    state->delay_embouchure = delay.embouchure;
    struct fmpm_coefficient_write writes[FMPM_VOICE_WRITES];
    struct fmpm_voice_context context = {.key = state->key, .event_key = state->event_key,
                                        .embouchure = state->delay_embouchure};
    int count = fmpm_voice_writes(&state->voice_bank, preset, tables, synth->performance.sources,
                                  context, false, false, writes);
    if (deliver(synth, writes, count) != 0 ||
        (synth->dsp.mode != 0 && state->throat_previous != state->motion.throat_period && write_throat(synth) != 0) ||
        setup_coefficients(synth) != 0 || refresh_eq(synth, true) != 0)
        return -1;
    int16_t position = fmpm_reed_position(preset, tables->modulation, synth->performance.sources, 0, 0);
    return child_coefficients(synth, position, delay.embouchure) != 0 || motion_coefficients(synth, 0, false) != 0 ? -1 : 0;
}

static int apply_gain(struct fmpm_synth *synth, uint8_t pressure, uint16_t *driver)
{
    struct fmpm_synth_control *state = &synth->control;
    const struct fmpm_voice_sources *tables = &synth->assets->voice;
    struct fmpm_coefficient_write writes[FMPM_GAIN_WRITES];
    struct fmpm_gain_context context = {
        .key = state->key, .event_key = state->event_key, .amplitude_gain = state->amplitude_gain,
        .pressure = pressure, .master_volume = synth->performance.master_volume,
    };
    if (fmpm_gain_coefficients(&synth->performance.preset, tables->presets, tables->envelopes,
                                tables->modulation, synth->performance.sources, context, writes) != 0)
        return -1;
    *driver = writes[4].word;
    int count = 0;
    for (unsigned i = 0; i < FMPM_GAIN_WRITES; ++i) {
        uint8_t mask = (uint8_t)(1u << i);
        if ((state->previous_valid & mask) == 0 || state->previous[i] != writes[i].word) {
            state->previous[i] = writes[i].word;
            state->previous_valid |= mask;
            writes[count++] = writes[i];
        }
    }
    return deliver(synth, writes, count);
}

static int apply_delay(struct fmpm_synth *synth, const struct fmpm_pitch_delay *delay)
{
    struct fmpm_synth_control *state = &synth->control;
    if (state->previous_lane == state->lane && state->previous[6] == delay->fraction &&
        state->previous[7] == delay->coarse && (state->previous_valid & 0xc0) == 0xc0)
        return 0;
    uint8_t slot = (uint8_t)(1 + 4 * state->lane);
    const struct fmpm_coefficient_write writes[2] = {{slot, delay->fraction}, {(uint8_t)(slot + 1), delay->coarse}};
    if (deliver(synth, writes, 2) != 0)
        return -1;
    state->previous[6] = delay->fraction;
    state->previous[7] = delay->coarse;
    state->previous_lane = state->lane;
    state->previous_valid |= 0xc0;
    return 0;
}

static int collect(struct fmpm_synth *synth, uint8_t pressure, bool note_on)
{
    struct fmpm_synth_control *state = &synth->control;
    const struct fmpm_preset *preset = &synth->performance.preset;
    const struct fmpm_voice_sources *tables = &synth->assets->voice;
    uint16_t driver;
    struct fmpm_pitch_delay delay;
    if (apply_gain(synth, pressure, &driver) != 0 ||
        primary_delay(synth, pressure, false, &delay) != 0 || apply_delay(synth, &delay) != 0)
        return -1;

    struct fmpm_voice_context context = {
        .driver_gain = driver, .key = state->key, .event_key = state->event_key,
        .pressure = pressure, .embouchure = note_on ? state->delay_embouchure : delay.embouchure,
        .vibrato_pitch = state->modulation.pitch, .envelope_pitch = state->pitch_modulation.pitch,
    };
    state->delay_embouchure = delay.embouchure;
    struct fmpm_coefficient_write writes[FMPM_VOICE_WRITES];
    int count = fmpm_voice_writes(&state->voice_bank, preset, tables, synth->performance.sources, context, false, true, writes);
    if (deliver(synth, writes, count) != 0)
        return -1;
    uint16_t filter;
    if (fmpm_resonator_cutoff(preset, tables->presets, tables->envelopes, synth->assets->lfo, tables->modulation,
                              state->key, state->pitch_base.fine, synth->performance.sources,
                              state->modulation.waveform, fmpm_resonator_envelope(preset, state->amplitude.level),
                              state->soft_pedal, &filter) != 0)
        return -1;
    if (!state->filter_valid || state->filter_previous != filter) {
        if (set_word(synth, synth->dsp.mode == 0 ? 0xcb : 0xc2, filter) != 0)
            return -1;
        state->filter_previous = filter;
        state->filter_valid = true;
    }
    int16_t position = fmpm_reed_position(preset, tables->modulation, synth->performance.sources,
                                          context.vibrato_pitch, context.envelope_pitch);
    return child_coefficients(synth, position, delay.embouchure) != 0 ||
           setup_coefficients(synth) != 0 || refresh_eq(synth, true) != 0 ||
           motion_coefficients(synth, pressure, note_on) != 0 ? -1 : 0;
}

static void observe_embouchure(struct fmpm_synth *synth)
{
    struct fmpm_synth_control *state = &synth->control;
    int16_t current = fmpm_sampled_embouchure(&synth->performance.preset, state->sources);
    int32_t difference = current - state->previous_embouchure;
    if (difference < -5 || difference > 5)
        fmpm_vibrato_release(&state->vibrato);
    state->previous_embouchure = current;
}

static int tick_controls(struct fmpm_synth *synth)
{
    struct fmpm_synth_control *state = &synth->control;
    const struct fmpm_preset *preset = &synth->performance.preset;
    if (!state->started)
        return 0;
    state->sources = fmpm_read_sources(preset, synth->performance.sources);
    state->pitch_modulation = fmpm_pitch_envelope_step(&state->pitch_envelope, preset);
    if (fmpm_vibrato_step(&state->vibrato, preset, synth->assets->voice.presets, synth->assets->lfo,
                          state->key, state->sources, &state->modulation) != 0)
        return -1;
    state->amplitude_gain = fmpm_amplitude_envelope_gain(fmpm_envelope_step(&state->amplitude,
                              &state->amplitude_config, 1), preset->element[0x3c2]);
    observe_embouchure(synth);
    return pressure_level(synth);
}

static int tick_dsp(struct fmpm_synth *synth, uint8_t pressure)
{
    return (synth->control.started ? collect(synth, pressure, false) : idle(synth)) != 0 ||
           refresh_eq(synth, false) != 0 ? -1 : 0;
}

static int tick(struct fmpm_synth *synth)
{
    int pressure = tick_controls(synth);
    return pressure < 0 ? -1 : tick_dsp(synth, (uint8_t)pressure);
}

static int begin_note(struct fmpm_synth *synth, struct fmpm_event event)
{
    struct fmpm_synth_control *state = &synth->control;
    const struct fmpm_preset *preset = &synth->performance.preset;
    const struct fmpm_voice_sources *tables = &synth->assets->voice;
    invalidate_derived(state);
    state->portamento = event.portamento;
    /* H8 02A598 samples the pedal on note selection. Both velocity paths
     * use that flag for the lifetime of the selected note. */
    state->soft_pedal = synth->performance.sources[67] >= 64;
    if (fmpm_vibrato_init(&state->vibrato, preset, tables->presets, tables->envelopes, synth->assets->lfo, event.model_key) != 0)
        return -1;
    state->modulation = (struct fmpm_vibrato_output){.pressure = 127, .waveform = state->modulation.waveform};
    if (event.retrigger) {
        uint8_t amplitude_velocity = fmpm_amplitude_velocity(preset->element, event.velocity, state->soft_pedal);
        if (fmpm_envelope_configure(preset, tables->presets, tables->envelopes,
                                    event.model_key, event.velocity, true, &state->pressure_config) != 0 ||
            fmpm_pitch_envelope_init(&state->pitch_envelope, preset, tables->presets, tables->envelopes,
                                      event.model_key, event.velocity) != 0 ||
            fmpm_envelope_configure(preset, tables->presets, tables->envelopes,
                                      event.event_key, amplitude_velocity, false, &state->amplitude_config) != 0)
            return -1;
        state->pressure.stage = state->pressure.level > state->pressure_config.thresholds[0] ? 1 : 0;
        state->amplitude = (struct fmpm_envelope){0};
    } else if (fmpm_envelope_legato_targets(preset, tables->presets, event.model_key,
                                            &state->pressure_config, &state->amplitude_config) != 0) {
        return -1;
    }
    state->pitch_modulation = fmpm_pitch_envelope_step(&state->pitch_envelope, preset);
    state->pitch_base = fmpm_pitch_base(preset, tables->envelopes, event.model_key, event.detune);
    if (!state->portamento || preset->part[0x61] == 0)
        state->lane ^= 1;
    state->amplitude_gain = fmpm_amplitude_envelope_gain(fmpm_envelope_step(&state->amplitude,
                              &state->amplitude_config, 1), preset->element[0x3c2]);
    state->key = event.model_key;
    state->event_key = event.event_key;
    state->started = state->gate = true;
    synth->dsp.allow_dormant_history = true;
    observe_embouchure(synth);
    state->previous_valid = 0;
    return 0;
}

enum fmpm_attack_history {
    ATTACK_KEEP_HISTORY, ATTACK_RESTORE_SEED, ATTACK_RESET_MODEL, ATTACK_CLEAR_WAVEGUIDE,
};

static unsigned attack_history(const struct fmpm_preset *preset)
{
    /* Match the model settings associated with the detached-attack fixes.
     * The same model can appear in a factory bank or in a Custom slot. */
    static const uint16_t addresses[] = {
        0x2a0, 0x2a1, 0x2c1, 0x2df, 0x2e0, 0x2f0, 0x304, 0x3c2,
        0x18a, 0x1f4, 0x17b, 0x60, 0x16f, 0x297, 0x296, 0x298,
    };
    static const struct {
        uint8_t key[sizeof(addresses) / sizeof(addresses[0])];
        uint8_t history;
    } modes[] = {
        {{1, 0, 0, 0, 127,  63, 0, 127, 1, 0, 1, 0,  64, 1,  2, 0}, ATTACK_RESTORE_SEED},     /* StoneHng */
        {{1, 0, 0, 0, 127,  51, 0, 127, 1, 0, 1, 0,  63, 2,  1, 0}, ATTACK_CLEAR_WAVEGUIDE}, /* Upright */
        {{1, 2, 0, 0,  96, 109, 5, 127, 1, 0, 0, 0, 111, 5, 16, 0}, ATTACK_RESET_MODEL},      /* SmooBass */
        {{0, 0, 2, 0, 120,  63, 8,   0, 1, 0, 1, 1,  64, 0,  0, 0}, ATTACK_RESET_MODEL},      /* ParaSynB */
        {{0, 0, 1, 0, 127,  63, 0, 127, 0, 0, 1, 0,  63, 0,  0, 0}, ATTACK_RESET_MODEL},      /* Moby */
        {{0, 0, 0, 0, 127,  64, 2, 127, 0, 0, 1, 0,   0, 0,  0, 0}, ATTACK_CLEAR_WAVEGUIDE}, /* Ophelia */
    };
    for (unsigned row = 0; row < sizeof(modes) / sizeof(modes[0]); ++row) {
        unsigned column = 0;
        while (column < sizeof(modes[row].key) && preset->element[addresses[column]] == modes[row].key[column])
            ++column;
        if (column == sizeof(modes[row].key))
            return modes[row].history;
    }
    return ATTACK_KEEP_HISTORY;
}

static int articulate(struct fmpm_synth *synth, struct fmpm_event event)
{
    struct fmpm_synth_control *state = &synth->control;
    const struct fmpm_preset *preset = &synth->performance.preset;
    const struct fmpm_voice_sources *tables = &synth->assets->voice;
    const uint8_t *sources = synth->performance.sources;
    unsigned history = attack_history(preset);
    if (history == ATTACK_RESTORE_SEED) {
        if (!state->started) {
            synth->attack_seed = fmpm_dsp_attack_seed(&synth->dsp);
        } else if (event.retrigger && !state->gate) {
            /* Reset the model and use the settled idle pressure from the
             * first attack. The new note still supplies its own controls. */
            if (start_control(synth, RELOAD_VOICE) != 0 || idle(synth) != 0)
                return -1;
            fmpm_dsp_restore_attack_seed(&synth->dsp, &synth->attack_seed);
        }
    } else if (event.retrigger && !state->gate && history == ATTACK_RESET_MODEL) {
        /* SmooBass, ParaSynB and Moby need the same idle model state on each
         * detached attack. The new note is articulated with live controls. */
        if (start_control(synth, RELOAD_VOICE) != 0 || idle(synth) != 0)
            return -1;
    } else if (event.retrigger && state->started && !state->gate && history == ATTACK_CLEAR_WAVEGUIDE) {
        /* Upright and Ophelia need clean waveguides after release. */
        fmpm_dsp_clear_waveguide_history(&synth->dsp);
    }
    if (route(synth) != 0)
        return -1;
    if (event.retrigger) {
        uint16_t initial_gain = 0;
        uint8_t envelope = fmpm_amplitude_envelope_gain(0, preset->element[0x3c2]);
        if ((state->started && fmpm_amplitude_coefficient(preset, tables->presets, tables->envelopes,
                tables->modulation, sources, state->event_key, envelope, &initial_gain) != 0) ||
            set_word(synth, 7, initial_gain) != 0)
            return -1;
    }
    struct fmpm_coefficient_write writes[FMPM_VOICE_WRITES];
    struct fmpm_voice_context context = {.key = event.model_key, .event_key = event.event_key,
                                        .embouchure = state->delay_embouchure};
    int count = fmpm_voice_writes(&state->voice_bank, preset, tables, sources, context, true, false, writes);
    if (deliver(synth, writes, count) != 0 || begin_note(synth, event) != 0)
        return -1;
    uint8_t pressure = pressure_level(synth);
    if (update_throat(synth) != 0 || (synth->dsp.mode != 0 && write_throat(synth) != 0))
        return -1;

    count = fmpm_waveguide_writes(&state->waveguide_bank, preset, tables, state->key, state->event_key,
                                  state->pitch_base, state->lane, writes);
    if (deliver(synth, writes, count) != 0 || collect(synth, pressure, true) != 0 ||
        set_word(synth, 0x21, (uint16_t)(state->lane * 32767)) != 0)
        return -1;
    state->previous_valid = 0;
    state->child.inputs_valid = false;
    if (event.retrigger) {
        count = fmpm_excitation_writes(preset, tables, state->key, event.velocity, state->delay_embouchure,
                                       state->pitch_base.fine, writes);
        if (deliver(synth, writes, count) != 0 || fmpm_dsp_reset_selector(&synth->dsp, 1, true) != 0 ||
            (preset->element[0x60] != 0 && fmpm_dsp_reset_selector(&synth->dsp, 2, true) != 0))
            return -1;
    }
    synth->phase = 0;
    return refresh_eq(synth, false);
}

static void release_voice(struct fmpm_synth_control *state)
{
    state->gate = false;
    invalidate_derived(state);
    state->pressure.stage = state->amplitude.stage = 3;
    fmpm_pitch_envelope_release(&state->pitch_envelope);
    state->previous_valid &= (uint8_t)~1;
}

static void retime_envelope(struct fmpm_synth *synth, unsigned parameter, uint8_t value)
{
    struct fmpm_synth_control *state = &synth->control;
    if (!state->started || (parameter != 0x1a && parameter != 0x1c))
        return;
    const struct fmpm_envelope_tables *tables = synth->assets->voice.envelopes;
    int32_t offset = (int32_t)value - 64;
    bool release = parameter == 0x1c;
    fmpm_envelope_retime(tables, &state->pressure_config, offset, release);
    fmpm_envelope_retime(tables, &state->amplitude_config, offset, release);
}

void fmpm_synth_voice_edit(struct fmpm_synth *synth, struct fmpm_voice_edit edit)
{
    if (!fmpm_performance_voice_edit(&synth->performance, edit))
        return;
    synth->control.voice_bank.static_curves_valid = false;
    synth->control.voice_bank.reed_curves_valid = false;
    if (edit.group == FMPM_VOICE_EDIT_PART)
        retime_envelope(synth, edit.address, edit.value);
    invalidate_derived(&synth->control);
}

static int handle_event(struct fmpm_synth *synth, struct fmpm_event event)
{
    struct fmpm_synth_control *state = &synth->control;
    switch (event.type) {
    case FMPM_NOTE:
        return articulate(synth, event);
    case FMPM_RELEASE:
        release_voice(state);
        return 0;
    case FMPM_SILENCE:
        return start_control(synth, RELOAD_VOICE);
    case FMPM_PATCH:
        return state->started ? start_control(synth, RELOAD_VOICE) : configure_voice(synth, RESET_IF_MODE_CHANGED);
    case FMPM_INVALID_PATCH:
        return 1;
    case FMPM_RESET_CONTROLS:
        if (event.release)
            release_voice(state);
        else
            invalidate_derived(state);
        return route(synth) != 0 ? -1 : refresh_eq(synth, false);
    case FMPM_CONTROL:
        retime_envelope(synth, event.part_parameter, event.value);
        switch (event.source) {
        case 6:
            if (event.part_parameter != 0)
                invalidate_derived(state);
            break;
        case 7: case 71: case 72: case 73: case 74: case 91: case 93: case 94:
            invalidate_derived(state);
            break;
        default:
            break;
        }
        return 0;
    case FMPM_NONE:
        return 0;
    }
    return -1;
}

int fmpm_synth_select(struct fmpm_synth *synth, unsigned bank, unsigned program,
                      uint8_t scratch[FMPM_PATCH_GROUP_BYTES])
{
    return handle_event(synth, fmpm_performance_select(&synth->performance, bank, program, scratch));
}

int fmpm_synth_replace_voice(struct fmpm_synth *synth, const uint8_t record[FMPM_PATCH_BYTES])
{
    return fmpm_synth_preview_voice(synth, record, NULL);
}

int fmpm_synth_apply_current(struct fmpm_synth *synth, const struct fmpm_preset *preset)
{
    struct fmpm_performance *performance = &synth->performance;
    if (fmpm_preset_mode(preset) < 0 || preset->element[0x42] > preset->element[0x43] ||
        preset->element[0x43] >= 128 || preset->part[0x0f] > preset->part[0x10] ||
        preset->header[10] > 2 || preset->header[13] > 1)
        return 1;
    performance->preset = *preset;
    performance->overrides_active = true;
    fmpm_performance_control_change(performance, 120, 0);
    if (start_control(synth, RELOAD_VOICE) == 0)
        return 0;
    int result = fmpm_synth_select(synth, performance->bank, performance->program, NULL);
    return result < 0 ? result : 1;
}

int fmpm_synth_preview_voice(struct fmpm_synth *synth, const uint8_t record[FMPM_PATCH_BYTES],
                             const struct fmpm_voice_overrides *edit)
{
    return fmpm_synth_preview_parts(synth, record, record + FMPM_PATCH_COMMON_BYTES, NULL, edit);
}

int fmpm_synth_preview_parts(struct fmpm_synth *synth, const uint8_t *common,
                             const uint8_t *element, const uint8_t *controls, const struct fmpm_voice_overrides *edit)
{
    struct fmpm_performance *performance = &synth->performance;
    if (fmpm_preset_load_parts(&performance->preset, performance->tables, common, element, controls) != 0)
        return -1;
    if (edit) {
        fmpm_voice_overrides_apply(&performance->preset, edit);
        performance->overrides_active = true;
    }
    fmpm_performance_control_change(performance, 120, 0);
    return start_control(synth, RELOAD_VOICE);
}

int fmpm_synth_discard_notes(struct fmpm_synth *synth, const uint32_t notes[4])
{
    return handle_event(synth, fmpm_performance_discard_notes(&synth->performance, notes));
}

int fmpm_synth_keyboard_note(struct fmpm_synth *synth, uint8_t key, uint8_t velocity, bool velocity_breath)
{
    return handle_event(synth, fmpm_performance_keyboard_note(&synth->performance, key, velocity, velocity_breath));
}

int fmpm_synth_control_change(struct fmpm_synth *synth, uint8_t controller, uint8_t value)
{
    return handle_event(synth, fmpm_performance_control_change(&synth->performance, controller, value));
}

int fmpm_synth_message(struct fmpm_synth *synth, uint8_t status, uint8_t first, uint8_t second,
                       uint8_t scratch[FMPM_PATCH_GROUP_BYTES])
{
    return handle_event(synth, fmpm_performance_message(&synth->performance, status, first, second, scratch));
}

int fmpm_synth_byte(struct fmpm_synth *synth, struct fmpm_midi_parser *parser, uint8_t byte,
                    uint8_t scratch[FMPM_PATCH_GROUP_BYTES])
{
    return handle_event(synth, fmpm_performance_byte(&synth->performance, parser, byte, scratch));
}

int fmpm_synth_render(struct fmpm_synth *synth, float *output, size_t frames)
{
    for (size_t i = 0; i < frames; ++i) {
        if (synth->phase >= FMPM_SAMPLE_RATE) {
            synth->phase -= FMPM_SAMPLE_RATE;
            if (tick(synth) != 0)
                return -1;
        }
        float dry;
        if (fmpm_dsp_render_frame(&synth->dsp, synth->cursor, &dry) != 0)
            return -1;
        output[i] = synth->control.started ? dry : 0.0f;
        --synth->cursor;
        synth->phase += FMPM_CONTROL_RATE;
    }
    return 0;
}

#ifdef FMPM_RENDER_PIPELINE
#ifdef PLAT_HOST
#define TONE_CALL(fn) (fn)
#else
static inline __attribute__((always_inline)) void *tone_function(void *fn)
{
    void *volatile held = fn;
    return held;
}
#define TONE_CALL(fn) ((__typeof__(&(fn)))tone_function((void *)&(fn)))
#endif
#if FMPM_NOISE_WORKER
int fmpm_synth_render_epoch(struct fmpm_synth *synth)
{
    if (synth->phase < FMPM_SAMPLE_RATE)
        return 0;
    synth->phase -= FMPM_SAMPLE_RATE;
    return tick(synth);
}

int fmpm_synth_prepare_epoch(struct fmpm_synth *synth)
{
    return tick_controls(synth);
}

int fmpm_synth_commit_epoch(struct fmpm_synth *synth, int pressure)
{
    if (pressure < 0)
        return -1;
    synth->phase -= FMPM_SAMPLE_RATE;
    return tick_dsp(synth, (uint8_t)pressure);
}

#endif

/* The caller drains the worker before each tick and gives us one epoch. */
int fmpm_synth_render_tone(struct fmpm_synth *synth, struct fmpm_post_input *out, unsigned frames)
{
#if FMPM_NOISE_WORKER
    if (fmpm_synth_render_epoch(synth) != 0)
        return -1;
#else
    if (synth->phase >= FMPM_SAMPLE_RATE) {
        synth->phase -= FMPM_SAMPLE_RATE;
        if (tick(synth) != 0)
            return -1;
    }
#endif
    if (TONE_CALL(fmpm_dsp_tone_batch)(&synth->dsp, synth->cursor, out, frames) != 0)
        return -1;
    synth->cursor -= frames;
    synth->phase += FMPM_CONTROL_RATE * frames;
    return 0;
}
#endif

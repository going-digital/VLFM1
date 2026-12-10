/* Controller setup is applied by the render owner. The SysEx parser only
 * needs these two bytes and may run on the USB or TRS polling path. */
static void fmpm_publish_sysex_setup(const struct fmpm_controller_setup *setup)
{
    fmpm_sysex_device = setup->receive_sysex ? setup->device : FMPM_MIDI_OFF;
}

static bool fmpm_sysex_allowed(uint8_t device)
{
    uint8_t configured = fmpm_sysex_device;
    return configured == FMPM_MIDI_ALL || configured == device;
}

static void fmpm_configure_breath(const struct fmpm_controller_setup *setup, bool demo)
{
    struct fmpm_performance *perf = &fmpm_voice.performance;
    uint8_t mode = demo ? FMPM_BREATH_WIND : setup->mode;
    if (perf->breath_mode != mode) {
        fmpm_audio.touch = (struct fmpm_touch_eg){0};
        perf->touch_generation = 0;
        perf->breath_mode = mode;
    }
    perf->breath_velocity_depth = setup->velocity_depth;
    perf->breath_velocity_offset = setup->velocity_offset;
}

static void fmpm_touch_tick(unsigned frames)
{
    struct fmpm_performance *perf = &fmpm_voice.performance;
    struct fmpm_touch_eg *eg = &fmpm_audio.touch;
    const struct fmpm_controller_setup *setup = &fmpm_audio.controller;
    if (perf->touch_generation == 0)
        return;
    if (eg->generation != perf->touch_generation) {
        const struct fmpm_envelope_tables *table = &factory_tables.typed.envelopes;
        unsigned time = setup->touch_time;
        eg->generation = perf->touch_generation;
        eg->starting_breath = perf->sources[BREATH_CC];
        eg->level = eg->starting_breath * 258;
        /* H8 005ae6: the Q8 envelope starts with two timed phases. */
        eg->lead = fmpm_attenuation(table, (127 - time) * 64) >> 6;
        eg->rates[0] = fmpm_attenuation(table, 0x1800 + time * 64);
        eg->rates[1] = fmpm_attenuation(table, 0x400 + time * 64);
        eg->rates[2] = fmpm_attenuation(table, 0x400 + time * 16);
        eg->countdown = eg->lead;
        eg->phase = 0;
    }
    /* Run Yamaha's 5 ms control tick against the FM-1 sample clock. */
    eg->clock += frames * 200;
    while (eg->clock >= FMPM_SAMPLE_RATE) {
        eg->clock -= FMPM_SAMPLE_RATE;
        int low = fmpm_scaled_breath(eg->starting_breath, setup->low_depth, setup->low_offset);
        int high = fmpm_scaled_breath(eg->starting_breath, setup->high_depth, setup->high_offset);
        int target = low + (high - low) * perf->sources[FMPM_SOURCE_CHANNEL_PRESSURE] / 127;
        int delta = target * 258 - eg->level;
        eg->level += (delta * eg->rates[eg->phase]) >> (delta > 0 ? 14 : 16);
        if (eg->phase < 2) {
            if (eg->countdown)
                --eg->countdown;
            else {
                ++eg->phase;
                eg->countdown = 2 * eg->lead;
            }
        }
        fmpm_performance_set_source(perf, BREATH_CC, (uint8_t)(eg->level >> 8));
    }
}

/* Edited delay settings use the native tap, feedback and cutoff data. */
static bool fmpm_select_parameter_delay(const uint8_t *effects, unsigned capacity)
{
    unsigned type = effects[41];
    bool stereo = false;
#if FMPM_FACTORY_STEREO_DELAY
    stereo = type == FMPM_DELAY_ECHO || type == FMPM_DELAY_CROSS;
#endif
    if ((!stereo && type != FMPM_DELAY_LR && type != FMPM_DELAY_LCR) || effects[42] ||
        effects[67] > 1 || (!effects[67] && effects[68]) || effects[62] > 127)
        return true;

    bool system = effects[67] == 1;
    uint8_t codes[2] = {255, 0};
    if (!system)
        fmpm_delay_mix_codes(effects[62], codes);
    float dry = fmpm_mixer_gain(codes[0]), wet = fmpm_mixer_gain(codes[1]);
    const float direct[2] = {dry, dry}, delayed[2] = {wet, wet};
    unsigned reserved = fmpm_reverb_history_samples;
    if (reserved > capacity)
        return false;
    float *history = fmpm_effect_history + reserved;
    capacity -= reserved;
    static const struct fmpm_delay_patch routes[] = {{.system = false}, {.system = true}};
#if FMPM_FACTORY_STEREO_DELAY
    if (stereo) {
        if (fmpm_delay_stereo_parameters(&fmpm_stereo_config, effects + 41, direct, delayed))
            return true;
        if (fmpm_delay_stereo_reset(&fmpm_variation_state.stereo_delay, &fmpm_stereo_config, history, capacity))
            return false;
        fmpm_variation_state.stereo_delay.right_only = type == FMPM_DELAY_CROSS && effects[50] == 1;
        static const struct fmpm_delay_patch stereo_routes[] = {{.stereo = 1}, {.system = true, .stereo = 1}};
        fmpm_delay_gains[DELAY_DRY][0] = fmpm_delay_gains[DELAY_DRY][1] = dry;
        fmpm_delay_gains[DELAY_WET][0] = fmpm_delay_gains[DELAY_WET][1] = wet;
        unsigned send = fmpm_system_send_code(effects[65]);
        fmpm_delay_gains[DELAY_TO_REVERB][0] = fmpm_delay_gains[DELAY_TO_REVERB][1] =
            fmpm_mixer_gain(send == 255 ? send : send - 8u);
        fmpm_delay_patch = &stereo_routes[system];
        return true;
    }
#endif
    struct fmpm_delay_lr_config config;
    if (fmpm_delay_lr_parameters(&config, effects + 41, direct, delayed))
        return true;

    if (fmpm_delay_lr_reset_split(&fmpm_variation_state.delay, &config, history, capacity,
                                  fmpm_delay_tail, EFFECT_TAIL_SAMPLES))
        return false;

    fmpm_delay_patch = &routes[system];
    return true;
}

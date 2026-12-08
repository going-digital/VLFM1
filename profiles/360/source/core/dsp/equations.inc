/* Pipe adds a fourth waveguide to the shared string/pipe feedback path. */
static FMPM_DSP_RAM_CODE uint32_t pipe_fourth_pressure(struct fmpm_dsp *v)
{
    const dsp_real fourth_mix_waveguide = waveguide_fourth_mix(v);
    dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce24u), (uint32_t)(fp_bits(v, fourth_mix_waveguide, 4)), 4);
    uint32_t word_1224 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009ce24u), 4));
    const int predicate_1235 = !flushes(word_1224);
    dsp_real signal_1246;
    if (predicate_1235) {
        signal_1246 = fourth_mix_waveguide;
    } else {
        const int predicate_1236 = (word_1224 == 0x0);
        dsp_real signal_1242;
        if (predicate_1236) {
            signal_1242 = fourth_mix_waveguide;
        } else {
            dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce24u), (uint32_t)(fp_bits(v, fourth_mix_waveguide, 4)), 4);
            const dsp_real state_94d68_1240 = dsp_constant(v, CONSTANT_ZERO);
            dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce24u), 0x0, 4);
            signal_1242 = state_94d68_1240;
        }
        signal_1246 = signal_1242;
    }
    return (uint32_t)(fp_bits(v, fp_mul(v, signal_1246, dsp_parameter(v, 0x8c)), 4));
}

static FMPM_DSP_RAM_CODE void pipe_write_fourth(struct fmpm_dsp *v, uint32_t fourth_pressure_bits, uint32_t cursor)
{
    const dsp_real signal_1943 = fp_mul(v, dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce1cu), 4), dsp_parameter(v, 0x99));
    uint32_t word_1944 = (uint32_t)(fp_bits(v, signal_1943, 4));
    uint32_t word_1951 = (uint32_t)(fp_bits(
        v,
        fp_add(v, fp_mul(v, fp_sub(v, signal_1943, dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce20u), 4)), dsp_parameter(v, 0x5e)),
               dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce20u), 4)),
        4));
    const int predicate_1962 = !flushes(word_1951);
    uint32_t word_1964;
    if (predicate_1962) {
        word_1964 = word_1951;
    } else {
        uint32_t word_1963 = (uint32_t)(dsp_constantBits(v, CONSTANT_ZERO));
        word_1964 = word_1963;
    }
    const dsp_real signal_1967 = fp_sub(v, fp_from_bits(v, word_1944, 4), fp_from_bits(v, word_1964, 4));
    dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce20u), word_1964, 4);
    uint32_t word_1970 = (uint32_t)(fp_bits(v, fp_add(v, signal_1967, fp_from_bits(v, fourth_pressure_bits, 4)), 4));
    uint32_t word_1971 = (word_1970 - 0x3f800000);
    const int predicate_1972 = (word_1970 < 0x3f800000);
    const int predicate_1977 = ((((word_1970 ^ 0x3f800000) & (word_1970 ^ word_1971)) & 0x80000000) != 0x0);
    const int predicate_1980 = ((word_1971 & 0x80000000) != 0x0);
    const int predicate_1981 = !predicate_1972;
    uint32_t word_1989;
    if (predicate_1981) {
        const int predicate_1982 = !predicate_1977;
        uint32_t word_1987;
        if (predicate_1982) {
            uint32_t fourth_bound_bits;
            if (predicate_1980) {
                uint32_t fourth_negative_limit_bits = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MIN));
                fourth_bound_bits = fourth_negative_limit_bits;
            } else {
                uint32_t word_1984 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MAX));
                fourth_bound_bits = word_1984;
            }
            word_1987 = fourth_bound_bits;
        } else {
            word_1987 = word_1970;
        }
        word_1989 = word_1987;
    } else {
        word_1989 = word_1970;
    }
    const int predicate_2000 = !flushes(word_1989);
    uint32_t word_2002;
    if (predicate_2000) {
        word_2002 = word_1989;
    } else {
        uint32_t word_2001 = (uint32_t)(dsp_constantBits(v, CONSTANT_ZERO));
        word_2002 = word_2001;
    }
    uint32_t word_2017 = (uint32_t)(dsp_stateBits(v, STATE_PRESSURE_PRODUCT));
    waveguide_write(v, BANK_FOURTH, cursor, word_2002);
    dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce1cu), word_2017, 4);
}

#if !FMPM_NOISE_WORKER
/* Both tone paths use the same noise and pressure-gate recurrences. */
static FMPM_DSP_RAM_CODE
#if FMPM_TONE_OPTIMISATIONS
__attribute__((noinline))
#else
__attribute__((always_inline)) inline
#endif
void prepare_breath_noise(struct fmpm_dsp *v)
{
    const dsp_real signal_741 = fp_mul(v, dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce2cu), 4), dsp_parameter(v, 0x67));
    const dsp_real signal_744 = fp_mul(v, dsp_parameter(v, 0x5a), dsp_fload(v, 0xc0094da0, 8));
    // Prepare noise feedback; filtering below still consumes the old source.
    const struct generated_noise generated_noise = noise_generate(v);
    const dsp_real signal_749 = fp_add(v, signal_741, dsp_parameter(v, 0x49));
    const dsp_real signal_751 = fp_add(v, signal_744, dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce40u), 4));
    uint32_t word_757 = (uint32_t)(fp_bits(v, signal_749, 4));
    const bool predicate_768 = within_unit(word_757);
    uint32_t word_775;
    if (predicate_768) {
        word_775 = word_757;
    } else {
        const int predicate_770 = ((word_757 & 0x80000000) != 0x0);
        uint32_t word_773;
        if (predicate_770) {
            uint32_t word_771 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MIN));
            word_773 = word_771;
        } else {
            uint32_t word_772 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MAX));
            word_773 = word_772;
        }
        word_775 = word_773;
    }
    const dsp_real signal_783 = fp_mul(v, signal_751, dsp_fload(v, 0xc0094db0, 8));
    const dsp_real signal_788 = fp_add(v, signal_783, dsp_fload(v, 0xc0094db0, 8));
    const dsp_real noise_lowpass_error =
        fp_sub(v, generated_noise.source, dsp_state(v, STATE_BREATH_NOISE_LOWPASS_HISTORY));
    const dsp_real signal_794 = fp_from_int(signed32((uint32_t)fp_integer(v, signal_788, 4)));
    const dsp_real noise_lowpass_step =
        fp_mul(v, noise_lowpass_error, dsp_coefficient(v, PARAMETER_BREATH_NOISE_LPF_CUTOFF));
    const dsp_real signal_800 = fp_mul(v, signal_794, dsp_fload(v, 0xc0094db8, 8));
    const dsp_real signal_803 = fp_mul(v, dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce28u), 4), dsp_parameter(v, 0x74));
    const dsp_real next_noise_lowpass =
        fp_add(v, noise_lowpass_step, dsp_state(v, STATE_BREATH_NOISE_LOWPASS_HISTORY));
    const dsp_real signal_809 = fp_sub(v, signal_751, signal_800);
    const dsp_real signal_811 = scale_power_of_two(v, signal_803, CONSTANT_NONLINEAR_SCALE, 16.0f);
    dsp_storeState(v, STATE_BREATH_NOISE_LOWPASS_HISTORY, (uint32_t)(fp_bits(v, next_noise_lowpass, 4)), 4);
    uint32_t word_815 = (uint32_t)(fp_bits(v, signal_809, 4));
    uint32_t word_816 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009ce44u), 4));
    uint32_t word_817 = (uint32_t)(dsp_load(v, 0xc0093da8, 4));
    dsp_storeState(v, STATE_PREVIOUS_PRESSURE_DRIVE, word_816, 4);
    uint32_t word_819 = (uint32_t)(fp_bits(v, signal_811, 4));
    const bool predicate_830 = within_unit(word_819);
    dsp_real signal_837;
    if (predicate_830) {
        signal_837 = signal_811;
    } else {
        const int predicate_832 = ((word_819 & 0x80000000) != 0x0);
        (void)(uint32_t)(fp_bits(v, signal_811, 4));
        dsp_real signal_836;
        if (predicate_832) {
            const dsp_real state_94d78_834 = dsp_constant(v, CONSTANT_CLIP_MIN);
            signal_836 = state_94d78_834;
        } else {
            const dsp_real state_94d7c_835 = dsp_constant(v, CONSTANT_CLIP_MAX);
            signal_836 = state_94d7c_835;
        }
        signal_837 = signal_836;
    }
    const dsp_real signal_843 = fp_mul(v, signal_837, dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce84u), 4));
    uint32_t word_844 = (uint32_t)(fp_bits(v, signal_843, 4));
    const int predicate_846 = (word_844 < 0x3f800000);
    dsp_real signal_860;
    if (predicate_846) {
        signal_860 = signal_843;
    } else {
        (void)(uint32_t)(fp_bits(v, signal_843, 4));
        const int predicate_856 = (signed32((uint32_t)(word_844)) < signed32((uint32_t)(0x3f800000)));
        dsp_real signal_859;
        if (predicate_856) {
            const dsp_real state_94d68_857 = dsp_constant(v, CONSTANT_ZERO);
            signal_859 = state_94d68_857;
        } else {
            const dsp_real state_94d7c_858 = dsp_constant(v, CONSTANT_CLIP_MAX);
            signal_859 = state_94d7c_858;
        }
        signal_860 = signal_859;
    }
    const dsp_real signal_863 = scale_power_of_two(v, signal_860, CONSTANT_PCM_SCALE, 32768.0f);
    if (word_817 == 0x0) {
        dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce40u), word_815, 4);
    } else {
        dsp_store(v, 0xc0093da8, 0x0, 4);
        dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce40u), 0x0, 4);
    }
    uint32_t word_868 = (uint32_t)(fp_integer(v, signal_863, 4));
    const dsp_real signal_871 = fp_mul(v, dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce40u), 4), dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce88u), 4));
    uint32_t word_872 = (0x3001 + word_868);
    uint32_t word_884 = (uint32_t)(dsp_stateBits(v, STATE_FRESH_PRESSURE_SHAPE));
    uint32_t word_895 = pressure_bits(v, word_872);
    dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce28u), word_884, 4);
    const dsp_real signal_900 = scale_power_of_two(v, signal_871, CONSTANT_NONLINEAR_SCALE, 16.0f);
    dsp_store(v, 0xc0093dbc, word_895, 4);
    dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce2cu), word_895, 4);
    const dsp_real signal_902 = scale_delay(v, signal_900);
    uint32_t word_903 = (uint32_t)(fp_integer(v, signal_902, 4));
    uint32_t word_904 = (0x3c00 + word_903);
    uint32_t word_916 = (word_904 + 0x1);
    const dsp_real signal_929 = fp_sub(v, signal_902, fp_from_int(signed32(word_903)));
    const dsp_real signal_944 = pressure_value(v, word_916);
    uint32_t word_955 = pressure_bits(v, word_904);
    const dsp_real signal_960 = fp_sub(v, signal_944, fp_from_bits(v, word_955, 4));
    const dsp_real signal_964 = fp_mul(v, signal_960, signal_929);
    const uint32_t word_983 = pressure_gate_word(v);
    const dsp_real signal_988 = fp_add(v, signal_964, fp_from_bits(v, word_955, 4));
    uint32_t word_989 = (uint32_t)(dsp_load(v, 0xc0093da0, 4));
    const dsp_real signal_991 = fp_mul(v, signal_988, dsp_parameter(v, 0x59));
    if (word_989 == 0x0) {
        dsp_storeState(v, STATE_PRESSURE_GATE_PHASE, word_983, 4);
    } else {
        dsp_store(v, 0xc0093da0, 0x0, 4);
        dsp_storeState(v, STATE_PRESSURE_GATE_PHASE, (uint32_t)(dsp_load(v, 0xc00939dc, 4)), 4);
    }
    const dsp_real signal_998 = fp_add(v, signal_991, dsp_parameter(v, 0x58));
    const int predicate_1003 = (signed32((uint32_t)(word_983)) < signed32((uint32_t)(0x0)));
    uint32_t word_1006;
    if (predicate_1003) {
        word_1006 = 0x0;
    } else {
        uint32_t word_1004 = (uint32_t)(dsp_load(v, 0xc00939d8, 4));
        word_1006 = word_1004;
    }
    const dsp_real signal_1008 = scale_power_of_two(v, signal_998, CONSTANT_DOUBLE_SCALE, 2.0f);
    const dsp_real noise_highpass_error = fp_sub(v, dsp_state(v, STATE_BREATH_NOISE_LOWPASS_HISTORY),
                                               dsp_state(v, STATE_BREATH_NOISE_HIGHPASS_HISTORY));
    dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce44u), (uint32_t)(fp_bits(v, signal_1008, 4)), 4);
    uint32_t word_1013 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009ce44u), 4));
    if (!(word_1013 < 0x3f800000)) {
        const int predicate_1024 = (signed32((uint32_t)(word_1013)) < signed32((uint32_t)(0x3f800000)));
        uint32_t word_1026;
        if (predicate_1024) {
            word_1026 = 0x0;
        } else {
            uint32_t word_1025 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MAX));
            word_1026 = word_1025;
        }
        dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce44u), word_1026, 4);
    }
    const dsp_real signal_1038 = fp_mul(v, dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce4cu), 4), dsp_parameter(v, 0x86));
    const dsp_real noise_highpass_step =
        fp_mul(v, noise_highpass_error, dsp_coefficient(v, PARAMETER_BREATH_NOISE_HPF_CUTOFF));
    const dsp_real signal_1042 = fp_sub(v, dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce4cu), 4), signal_1038);
    const dsp_real next_noise_highpass_history =
        fp_add(v, noise_highpass_step, dsp_state(v, STATE_BREATH_NOISE_HIGHPASS_HISTORY));
    const dsp_real signal_1046 = fp_add(v, signal_1042, fp_from_bits(v, word_1006, 4));
    dsp_storeState(v, STATE_BREATH_NOISE_HIGHPASS_HISTORY, (uint32_t)(fp_bits(v, next_noise_highpass_history, 4)),
                   4);
    const dsp_real filtered_breath_noise =
        fp_sub(v, dsp_state(v, STATE_BREATH_NOISE_LOWPASS_HISTORY), next_noise_highpass_history);
    const dsp_real signal_1093 = commit_bounded(v, DSP_POST_INITIAL_ADDRESS(0xc009ce4cu), signal_1046);
    dsp_store(v, 0xc0093dd4, (uint32_t)(fp_bits(v, signal_1093, 4)), 4);
    dsp_storeState(v, STATE_PRESSURE_GATE_CONTROL, (uint32_t)(fp_bits(v, signal_1093, 4)), 4);
    uint32_t word_1100 = (uint32_t)(fp_bits(v, filtered_breath_noise, 4));
    const bool predicate_1111 = within_unit(word_1100);
    dsp_real bounded_breath_noise;
    if (predicate_1111) {
        bounded_breath_noise = filtered_breath_noise;
    } else {
        const int predicate_1113 = ((word_1100 & 0x80000000) != 0x0);
        (void)(uint32_t)(fp_bits(v, filtered_breath_noise, 4));
        dsp_real signal_1117;
        if (predicate_1113) {
            const dsp_real state_94d78_1115 = dsp_constant(v, CONSTANT_CLIP_MIN);
            signal_1117 = state_94d78_1115;
        } else {
            const dsp_real state_94d7c_1116 = dsp_constant(v, CONSTANT_CLIP_MAX);
            signal_1117 = state_94d7c_1116;
        }
        bounded_breath_noise = signal_1117;
    }
    const dsp_real scaled_breath_noise = fp_mul(v, bounded_breath_noise, fp_from_bits(v, word_775, 4));
    // Reset gates the pending feedback, not the current filtered excitation.
    const struct gated_noise gated_noise = noise_gate(v, generated_noise.next_bits, scaled_breath_noise);
    const dsp_real noise_biased_level = fp_add(v, gated_noise.level, dsp_constant(v, CONSTANT_HALF));
    noise_commit(v, gated_noise.next_bits);
    dsp_storeState(v, STATE_BIASED_BREATH_NOISE, (uint32_t)(fp_bits(v, noise_biased_level, 4)), 4);
    uint32_t word_1143 = (uint32_t)(dsp_stateBits(v, STATE_BIASED_BREATH_NOISE));
    if (!within_unit(word_1143)) {
        const int predicate_1156 = ((word_1143 & 0x80000000) != 0x0);
        uint32_t word_1159;
        if (predicate_1156) {
            uint32_t word_1157 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MIN));
            word_1159 = word_1157;
        } else {
            uint32_t word_1158 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MAX));
            word_1159 = word_1158;
        }
        dsp_storeState(v, STATE_BIASED_BREATH_NOISE, word_1159, 4);
    }
}

#endif

static FMPM_DSP_RAM_CODE dsp_real core_waveguide(struct fmpm_dsp *v, bool pipe)
{
    const uint32_t sample_cursor = (uint32_t)dsp_stateBits(v, STATE_SAMPLE_CURSOR);
    const uint32_t wrapped = sample_cursor & (WAVEGUIDE_SAMPLES - 1u);
    dsp_storeState(v, STATE_WRAPPED_CURSOR, wrapped, 4);
    if (!v->skip_smoothing)
        smooth(v);
    prepare_blended(v);
    uint32_t returns[4];
    struct fmpm_noise_preview *preview = v->noise_preview;
    uint8_t mask = 0;
    if (preview && preview->preview_taps && v->noise_frame >= preview->tap_first &&
        noise_frame_ready(v, preview, v->noise_frame)) {
        mask = preview->preview_taps;
    }
    const dsp_real left = dsp_state(v, STATE_PERIOD_COMPLEMENT_WEIGHT);
    const dsp_real right = dsp_coefficient(v, PARAMETER_PERIOD_BLEND);
    const bool lane_a = left == ds(1.0f, 0.0f) && right == 0;
    const bool lane_b = left == 0 && right == ds(1.0f, 0.0f);
    const bool single_tap = (lane_a || lane_b) && v->bounded_waveguides &&
                            dsp_constantBits(v, CONSTANT_DELAY_LENGTH) == UINT32_C(0x45000000);
    /* This tap only feeds the output mix. A zero output coefficient
     * suppresses every finite tap exactly. Leave the regular path enabled
     * for DSP words outside the checked delay and mix ranges. */
    const bool omit_scaled = smooth_current(v, PARAMETER_SCALED_RETURN_OUTPUT_MIX) == 0 &&
        v->bounded_waveguides && dsp_constantBits(v, CONSTANT_DELAY_LENGTH) == UINT32_C(0x45000000) &&
        dsp_stateBits(v, STATE_SCALED_PERIOD_A) <= UINT32_C(0x3f800000) &&
        dsp_stateBits(v, STATE_SCALED_PERIOD_B) <= UINT32_C(0x3f800000) &&
        ((uint32_t)(left >> 32) & UINT32_C(0x7fffffff)) <= UINT32_C(0x3f800000) &&
        ((uint32_t)(right >> 32) & UINT32_C(0x7fffffff)) <= UINT32_C(0x3f800000);
    const unsigned last = omit_scaled ? PATH_COMPLEMENT : PATH_SCALED;
    returns[PATH_SCALED] = 0;
    for (unsigned path = PATH_PRIMARY; path <= last; ++path) {
        const uint8_t bit = 1u << path;
        if ((mask & bit) && v->noise_frame < preview->tap_until[path]) {
            uint32_t word = preview->returns[v->noise_frame][path];
            if (!(preview->endpoint_taps & bit) ||
                (word != WAVEGUIDE_FALLBACK && v->bounded_waveguides)) {
                returns[path] = word;
                continue;
            }
        }
        if (single_tap) {
            uint32_t word = waveguide_live_endpoint(v, path, sample_cursor, lane_a);
            if (word != WAVEGUIDE_FALLBACK) {
                returns[path] = word;
                continue;
            }
        }
        returns[path] = waveguide_blended_word(v, path, sample_cursor, true);
    }
    uint32_t primary_return_bits = returns[PATH_PRIMARY];
    uint32_t half_period_return_bits = returns[PATH_HALF_PERIOD];
    dsp_storeState(v, STATE_COMPLEMENT_WAVEGUIDE_RETURN, returns[PATH_COMPLEMENT], 4);
    dsp_storeState(v, STATE_SCALED_WAVEGUIDE_RETURN, returns[PATH_SCALED], 4);
    const uint32_t return_drive_bits = return_process(v, primary_return_bits, half_period_return_bits);
    prepare_breath_noise(v);
    uint32_t fourth_pressure_bits = 0;
#if FMPM_TONE_OPTIMISATIONS
    /* In this mode the fourth ring starts clear, has one writer, and
     * stays clear while its injection gain and two filter latches are zero. */
    bool quiet_fourth = pipe && v->fourth_zero &&
        (dsp_stateBits(v, 0xc00937c0u + 4 * 0x99u) |
         dsp_stateBits(v, DSP_POST_INITIAL_ADDRESS(0xc009ce20u)) |
         dsp_stateBits(v, DSP_POST_INITIAL_ADDRESS(0xc009ce24u))) == 0 &&
        (dsp_stateBits(v, 0xc00937c0u + 4 * 0x61u) & UINT32_C(0x7fffffff)) < UINT32_C(0x3f800000) &&
        dsp_stateBits(v, 0xc00937c0u + 4 * 0x1au) <= UINT32_C(0x3f800000);
    if (pipe && !quiet_fourth) {
        v->fourth_zero = false;
        fourth_pressure_bits = pipe_fourth_pressure(v);
    }
#else
    if (pipe)
        fourth_pressure_bits = pipe_fourth_pressure(v);
#endif
    const struct pressure_inputs pressure_inputs = pressure_prepare(v, fourth_pressure_bits, return_drive_bits);
    uint32_t reed_output_bits =
        reed_process(v, pressure_inputs.reed_drive_bits, pressure_inputs.old_slit);
    pressure_update_shape(v, pressure_inputs, reed_output_bits);
    uint32_t cursor = wrapped << 2;
    if (pipe) {
#if FMPM_TONE_OPTIMISATIONS
        if (quiet_fourth)
            dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce1cu), dsp_stateBits(v, STATE_PRESSURE_PRODUCT), 4);
        else
#endif
            pipe_write_fourth(v, fourth_pressure_bits, cursor);
    }
    uint32_t correction_gate_bits = (uint32_t)dsp_stateBits(v, STATE_PRESSURE_GATE_CONTROL);
    const dsp_real correction_force = dsp_state(v, STATE_PRESSURE_FORCE);
    uint32_t correction_noise_bits = (uint32_t)(dsp_stateBits(v, STATE_BIASED_BREATH_NOISE));
    const uint32_t corrected_output_bits =
        pressure_correct_mix(v, correction_force, correction_gate_bits, correction_noise_bits);
    const dsp_real signal_2315 =
        fp_mul(v, dsp_state(v, STATE_HALF_RETURN_OUTPUT), dsp_coefficient(v, PARAMETER_COMPLEMENT_RETURN_GAIN));
    const dsp_real signal_2318 =
        fp_mul(v, dsp_state(v, STATE_COMPLEMENT_WAVEGUIDE_RETURN), dsp_coefficient(v, PARAMETER_HALF_RETURN_MIX));
    const dsp_real signal_2321 = fp_mul(v, dsp_state(v, STATE_DRIVER_SIGNAL), dsp_parameter(v, 0x7b));
    const dsp_real signal_2324 = fp_mul(v, dsp_state(v, STATE_DRIVER_SIGNAL), dsp_parameter(v, 0x78));
    const dsp_real signal_2325 = fp_add(v, signal_2315, signal_2318);
    const dsp_real signal_2327 = fp_add(v, signal_2321, dsp_state(v, STATE_COMPLEMENT_RETURN_MIX));
    const dsp_real signal_2329 = fp_add(v, signal_2324, dsp_state(v, STATE_PRIMARY_RETURN_OUTPUT));
    uint32_t auxiliary = (uint32_t)fp_bits(v, signal_2325, 4);
    uint32_t primary = (uint32_t)fp_bits(v, signal_2327, 4);
    uint32_t secondary = (uint32_t)fp_bits(v, signal_2329, 4);
    auxiliary = flushes(auxiliary) ? 0 : auxiliary;
    primary = flushes(primary) ? 0 : primary;
    secondary = flushes(secondary) ? 0 : secondary;
    dsp_store(v, 0xc0093ddc, secondary, 4);
    waveguide_write(v, BANK_PRIMARY, cursor, primary);
    waveguide_write(v, BANK_SECONDARY, cursor, secondary);
    waveguide_write(v, BANK_AUXILIARY, cursor, auxiliary);
    return fp_from_bits(v, corrected_output_bits, 4);
}

static FMPM_DSP_RAM_CODE dsp_real core_retained(struct fmpm_dsp *v)
{
    dsp_storeState(v, STATE_WRAPPED_CURSOR, ((uint32_t)(dsp_stateBits(v, STATE_SAMPLE_CURSOR)) & 0x7ff), 4);
    if (!v->skip_smoothing)
        smooth(v);
    prepare_retained(v);
    uint32_t primary_return_bits = (uint32_t)(fp_bits(v, waveguide_single(v, PATH_PRIMARY), 4));
    uint32_t half_period_return_bits = (uint32_t)(fp_bits(v, waveguide_single(v, PATH_HALF_PERIOD), 4));
    uint32_t complement_return_bits = (uint32_t)(fp_bits(v, waveguide_single(v, PATH_COMPLEMENT), 4));
    uint32_t word_242 = (uint32_t)(dsp_stateBits(v, STATE_SCALED_PERIOD_B));
    dsp_storeState(v, STATE_COMPLEMENT_WAVEGUIDE_RETURN, complement_return_bits, 4);
    dsp_storeState(v, STATE_SCALED_WAVEGUIDE_RETURN,
                   (uint32_t)(fp_bits(v, waveguide_single_bits(v, PATH_SCALED, word_242), 4)), 4);
    const uint32_t return_drive_bits = return_process(v, primary_return_bits, half_period_return_bits);
    const dsp_real signal_443 = fp_mul(v, dsp_parameter(v, 0x63), dsp_parameter(v, 0x64));
    uint32_t word_444 = (uint32_t)(dsp_stateBits(v, STATE_PRIMARY_RETURN_OUTPUT));
    dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce64u), (uint32_t)(fp_bits(v, fp_add(v, signal_443, dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce64u), 4)), 4)), 4);
    uint32_t word_448 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009ce64u), 4));
    uint32_t word_449 = (word_448 - 0xbf800000);
    const int predicate_450 = (word_448 < 0xbf800000);
    const int predicate_455 = ((((word_448 ^ 0xbf800000) & (word_448 ^ word_449)) & 0x80000000) != 0x0);
    const int predicate_456 = (word_449 == 0x0);
    uint32_t word_477;
    if (predicate_455) {
        dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce64u),
                  (uint32_t)(fp_bits(v, fp_sub(v, dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce64u), 4), dsp_constant(v, CONSTANT_TWO)), 4)),
                  4);
        word_477 = 0x1;
    } else {
        const int predicate_465 = (!predicate_450 && !predicate_456);
        uint32_t word_471;
        if (predicate_465) {
            dsp_store(
                v, DSP_POST_INITIAL_ADDRESS(0xc009ce64u),
                (uint32_t)(fp_bits(v, fp_add(v, dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce64u), 4), dsp_constant(v, CONSTANT_TWO)), 4)),
                4);
            word_471 = 0xffffffff;
        } else {
            word_471 = 0x0;
        }
        word_477 = word_471;
    }
    const dsp_real signal_490 = fp_sub(
        v, fp_mul(v, dsp_parameter(v, 0x09), fp_from_bits(v, word_444, 4)),
        fp_add(v, fp_mul(v, dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce68u), 4), dsp_parameter(v, 0x72)), dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce6cu), 4)));
    uint32_t word_491 = (uint32_t)(fp_bits(v, signal_490, 4));
    uint32_t word_492 = (word_491 - 0x3f800000);
    const int predicate_493 = (word_491 < 0x3f800000);
    const int predicate_498 = ((((word_491 ^ 0x3f800000) & (word_491 ^ word_492)) & 0x80000000) != 0x0);
    const int predicate_501 = ((word_492 & 0x80000000) != 0x0);
    const int predicate_502 = !predicate_493;
    uint32_t word_510;
    if (predicate_502) {
        const int predicate_503 = !predicate_498;
        uint32_t word_508;
        if (predicate_503) {
            uint32_t word_506;
            if (predicate_501) {
                uint32_t word_504 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MIN));
                word_506 = word_504;
            } else {
                uint32_t word_505 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MAX));
                word_506 = word_505;
            }
            word_508 = word_506;
        } else {
            word_508 = word_491;
        }
        word_510 = word_508;
    } else {
        word_510 = word_491;
    }
    uint32_t word_516 = (uint32_t)(fp_bits(
        v, fp_add(v, fp_mul(v, fp_from_bits(v, word_510, 4), dsp_parameter(v, 0x57)), dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce68u), 4)),
        4));
    uint32_t word_517 = (word_516 - 0x3f800000);
    const int predicate_518 = (word_516 < 0x3f800000);
    const int predicate_523 = ((((word_516 ^ 0x3f800000) & (word_516 ^ word_517)) & 0x80000000) != 0x0);
    const int predicate_526 = ((word_517 & 0x80000000) != 0x0);
    const int predicate_527 = !predicate_518;
    uint32_t word_535;
    if (predicate_527) {
        const int predicate_528 = !predicate_523;
        uint32_t word_533;
        if (predicate_528) {
            uint32_t word_531;
            if (predicate_526) {
                uint32_t word_529 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MIN));
                word_531 = word_529;
            } else {
                uint32_t word_530 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MAX));
                word_531 = word_530;
            }
            word_533 = word_531;
        } else {
            word_533 = word_516;
        }
        word_535 = word_533;
    } else {
        word_535 = word_516;
    }
    const dsp_real signal_538 = fp_mul(v, fp_from_bits(v, word_535, 4), dsp_parameter(v, 0x57));
    dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce68u), word_535, 4);
    uint32_t word_541 = (uint32_t)(fp_bits(v, fp_add(v, signal_538, dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce6cu), 4)), 4));
    uint32_t word_542 = (word_541 - 0x3f800000);
    const int predicate_543 = (word_541 < 0x3f800000);
    const int predicate_548 = ((((word_541 ^ 0x3f800000) & (word_541 ^ word_542)) & 0x80000000) != 0x0);
    const int predicate_551 = ((word_542 & 0x80000000) != 0x0);
    const int predicate_552 = !predicate_543;
    uint32_t word_560;
    if (predicate_552) {
        const int predicate_553 = !predicate_548;
        uint32_t word_558;
        if (predicate_553) {
            uint32_t word_556;
            if (predicate_551) {
                uint32_t word_554 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MIN));
                word_556 = word_554;
            } else {
                uint32_t word_555 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MAX));
                word_556 = word_555;
            }
            word_558 = word_556;
        } else {
            word_558 = word_541;
        }
        word_560 = word_558;
    } else {
        word_560 = word_541;
    }
    const dsp_real state_94d68_561 = dsp_constant(v, CONSTANT_ZERO);
    const dsp_real state_9ce64_562 = dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce64u), 4);
    dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce6cu), word_560, 4);
    const int predicate_568 = (((state_94d68_561 > state_9ce64_562) - (state_94d68_561 < state_9ce64_562)) > 0);
    uint32_t word_571;
    if (predicate_568) {
        uint32_t word_569 = (uint32_t)(dsp_constantBits(v, CONSTANT_ZERO));
        word_571 = word_569;
    } else {
        uint32_t word_570 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MAX));
        word_571 = word_570;
    }
    uint32_t word_575 = (uint32_t)(fp_bits(
        v, fp_mul(v, dsp_constant(v, CONSTANT_NONLINEAR_SCALE), fp_from_bits(v, word_535, 4)), 4));
    uint32_t word_576 = (word_575 - 0x3f800000);
    const int predicate_577 = (word_575 < 0x3f800000);
    const int predicate_582 = ((((word_575 ^ 0x3f800000) & (word_575 ^ word_576)) & 0x80000000) != 0x0);
    const int predicate_585 = ((word_576 & 0x80000000) != 0x0);
    const int predicate_586 = !predicate_577;
    uint32_t word_594;
    if (predicate_586) {
        const int predicate_587 = !predicate_582;
        uint32_t word_592;
        if (predicate_587) {
            uint32_t word_590;
            if (predicate_585) {
                uint32_t word_588 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MIN));
                word_590 = word_588;
            } else {
                uint32_t word_589 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MAX));
                word_590 = word_589;
            }
            word_592 = word_590;
        } else {
            word_592 = word_575;
        }
        word_594 = word_592;
    } else {
        word_594 = word_575;
    }
    uint32_t word_600 =
        (uint32_t)(fp_bits(v,
                           fp_mul(v, fp_mul(v, fp_from_bits(v, word_571, 4), fp_from_bits(v, word_594, 4)),
                                  dsp_constant(v, CONSTANT_NONLINEAR_SCALE)),
                           4));
    uint32_t word_601 = (word_600 - 0x3f800000);
    const int predicate_602 = (word_600 < 0x3f800000);
    const int predicate_607 = ((((word_600 ^ 0x3f800000) & (word_600 ^ word_601)) & 0x80000000) != 0x0);
    const int predicate_610 = ((word_601 & 0x80000000) != 0x0);
    const int predicate_611 = !predicate_602;
    uint32_t word_619;
    if (predicate_611) {
        const int predicate_612 = !predicate_607;
        uint32_t word_617;
        if (predicate_612) {
            uint32_t word_615;
            if (predicate_610) {
                uint32_t word_613 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MIN));
                word_615 = word_613;
            } else {
                uint32_t word_614 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MAX));
                word_615 = word_614;
            }
            word_617 = word_615;
        } else {
            word_617 = word_600;
        }
        word_619 = word_617;
    } else {
        word_619 = word_600;
    }
    uint32_t word_625 = (uint32_t)(fp_bits(
        v, fp_add(v, fp_mul(v, fp_from_bits(v, word_619, 4), dsp_parameter(v, 0x81)), dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce70u), 4)),
        4));
    uint32_t word_626 = (word_625 - 0x3f800000);
    const int predicate_627 = (word_625 < 0x3f800000);
    const int predicate_632 = ((((word_625 ^ 0x3f800000) & (word_625 ^ word_626)) & 0x80000000) != 0x0);
    const int predicate_635 = ((word_626 & 0x80000000) != 0x0);
    const int predicate_636 = !predicate_627;
    uint32_t word_644;
    if (predicate_636) {
        const int predicate_637 = !predicate_632;
        uint32_t word_642;
        if (predicate_637) {
            uint32_t word_640;
            if (predicate_635) {
                uint32_t word_638 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MIN));
                word_640 = word_638;
            } else {
                uint32_t word_639 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MAX));
                word_640 = word_639;
            }
            word_642 = word_640;
        } else {
            word_642 = word_625;
        }
        word_644 = word_642;
    } else {
        word_644 = word_625;
    }
    const int predicate_645 = (word_477 == 0x0);
    uint32_t word_652;
    if (predicate_645) {
        uint32_t word_648 = (uint32_t)(dsp_stateBits(v, STATE_PERIOD_FEEDBACK_SIGNAL));
        dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce70u), word_644, 4);
        word_652 = word_648;
    } else {
        dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce70u), (uint32_t)(dsp_constantBits(v, CONSTANT_ZERO)), 4);
        dsp_storeState(v, STATE_PERIOD_FEEDBACK_SIGNAL, word_644, 4);
        word_652 = word_644;
    }
    uint32_t word_658 = (uint32_t)(fp_bits(
        v,
        fp_add(v, fp_mul(v, dsp_constant(v, CONSTANT_Q15_STEP), dsp_coefficient(v, PARAMETER_PERIOD_FINE_B)),
               dsp_coefficient(v, PARAMETER_PERIOD_BASE_B)),
        4));
    uint32_t word_659 = (word_658 - 0x3f800000);
    const int predicate_660 = (word_658 < 0x3f800000);
    const int predicate_665 = ((((word_658 ^ 0x3f800000) & (word_658 ^ word_659)) & 0x80000000) != 0x0);
    const int predicate_668 = ((word_659 & 0x80000000) != 0x0);
    const int predicate_669 = !predicate_660;
    uint32_t word_677;
    if (predicate_669) {
        const int predicate_670 = !predicate_665;
        uint32_t word_675;
        if (predicate_670) {
            uint32_t word_673;
            if (predicate_668) {
                uint32_t word_671 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MIN));
                word_673 = word_671;
            } else {
                uint32_t word_672 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MAX));
                word_673 = word_672;
            }
            word_675 = word_673;
        } else {
            word_675 = word_658;
        }
        word_677 = word_675;
    } else {
        word_677 = word_658;
    }
    uint32_t word_683 = (uint32_t)(fp_bits(
        v,
        fp_add(v, fp_mul(v, fp_from_bits(v, word_652, 4), dsp_parameter(v, 0x80)), fp_from_bits(v, word_677, 4)),
        4));
    uint32_t word_684 = (word_683 - 0x3f800000);
    const int predicate_685 = (word_683 < 0x3f800000);
    const int predicate_690 = ((((word_683 ^ 0x3f800000) & (word_683 ^ word_684)) & 0x80000000) != 0x0);
    const int predicate_693 = ((word_684 & 0x80000000) != 0x0);
    const bool predicate_694 = !predicate_685;
    uint32_t word_702;
    if (predicate_694) {
        const int predicate_695 = !predicate_690;
        uint32_t word_700;
        if (predicate_695) {
            uint32_t word_698;
            if (predicate_693) {
                uint32_t word_696 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MIN));
                word_698 = word_696;
            } else {
                uint32_t word_697 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MAX));
                word_698 = word_697;
            }
            word_700 = word_698;
        } else {
            word_700 = word_683;
        }
        word_702 = word_700;
    } else {
        word_702 = word_683;
    }
    dsp_storeState(v, STATE_RETAINED_PERIOD, word_702, 4);
    dsp_store(v, 0xc0093dd0, word_702, 4);
    prepare_breath_noise(v);
    const dsp_real fourth_mix_waveguide = waveguide_fourth_mix(v);
    dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce24u), (uint32_t)(fp_bits(v, fourth_mix_waveguide, 4)), 4);
    uint32_t word_1188 = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009ce24u), 4));
    const int predicate_1199 = !flushes(word_1188);
    dsp_real signal_1210;
    if (predicate_1199) {
        signal_1210 = fourth_mix_waveguide;
    } else {
        const int predicate_1200 = (word_1188 == 0x0);
        dsp_real signal_1206;
        if (predicate_1200) {
            signal_1206 = fourth_mix_waveguide;
        } else {
            dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce24u), (uint32_t)(fp_bits(v, fourth_mix_waveguide, 4)), 4);
            const dsp_real state_94d68_1204 = dsp_constant(v, CONSTANT_ZERO);
            dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce24u), 0x0, 4);
            signal_1206 = state_94d68_1204;
        }
        signal_1210 = signal_1206;
    }
    uint32_t word_1217 = (uint32_t)(fp_bits(v, fp_mul(v, signal_1210, dsp_parameter(v, 0x8c)), 4));
    const struct pressure_inputs pressure_inputs = pressure_prepare(v, word_1217, return_drive_bits);
    uint32_t reed_output_bits =
        reed_process(v, pressure_inputs.reed_drive_bits, pressure_inputs.old_slit);
    pressure_update_shape(v, pressure_inputs, reed_output_bits);
    const dsp_real signal_1907 = fp_mul(v, dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce1cu), 4), dsp_parameter(v, 0x99));
    uint32_t word_1908 = (uint32_t)(fp_bits(v, signal_1907, 4));
    uint32_t word_1915 = (uint32_t)(fp_bits(
        v,
        fp_add(v, fp_mul(v, fp_sub(v, signal_1907, dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce20u), 4)), dsp_parameter(v, 0x5e)),
               dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce20u), 4)),
        4));
    const int predicate_1926 = !flushes(word_1915);
    uint32_t word_1928;
    if (predicate_1926) {
        word_1928 = word_1915;
    } else {
        uint32_t word_1927 = (uint32_t)(dsp_constantBits(v, CONSTANT_ZERO));
        word_1928 = word_1927;
    }
    const dsp_real signal_1931 = fp_sub(v, fp_from_bits(v, word_1908, 4), fp_from_bits(v, word_1928, 4));
    dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce20u), word_1928, 4);
    uint32_t word_1934 = (uint32_t)(fp_bits(v, fp_add(v, signal_1931, fp_from_bits(v, word_1217, 4)), 4));
    uint32_t word_1935 = (word_1934 - 0x3f800000);
    const int predicate_1936 = (word_1934 < 0x3f800000);
    const int predicate_1941 = ((((word_1934 ^ 0x3f800000) & (word_1934 ^ word_1935)) & 0x80000000) != 0x0);
    const int predicate_1944 = ((word_1935 & 0x80000000) != 0x0);
    const int predicate_1945 = !predicate_1936;
    uint32_t word_1953;
    if (predicate_1945) {
        const int predicate_1946 = !predicate_1941;
        uint32_t word_1951;
        if (predicate_1946) {
            uint32_t word_1949;
            if (predicate_1944) {
                uint32_t word_1947 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MIN));
                word_1949 = word_1947;
            } else {
                uint32_t word_1948 = (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MAX));
                word_1949 = word_1948;
            }
            word_1951 = word_1949;
        } else {
            word_1951 = word_1934;
        }
        word_1953 = word_1951;
    } else {
        word_1953 = word_1934;
    }
    const int predicate_1964 = !flushes(word_1953);
    uint32_t word_1966;
    if (predicate_1964) {
        word_1966 = word_1953;
    } else {
        uint32_t word_1965 = (uint32_t)(dsp_constantBits(v, CONSTANT_ZERO));
        word_1966 = word_1965;
    }
    uint32_t word_1968 = ((uint32_t)(dsp_stateBits(v, STATE_WRAPPED_CURSOR)) << 0x2);
    uint32_t word_1981 = (uint32_t)(dsp_stateBits(v, STATE_PRESSURE_PRODUCT));
    waveguide_write(v, BANK_FOURTH, word_1968, word_1966);
    uint32_t correction_gate_bits = (uint32_t)(dsp_stateBits(v, STATE_PRESSURE_GATE_CONTROL));
    dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce1cu), word_1981, 4);
    const dsp_real correction_force = dsp_state(v, STATE_PRESSURE_FORCE);
    uint32_t correction_noise_bits = (uint32_t)(dsp_stateBits(v, STATE_BIASED_BREATH_NOISE));
    const uint32_t corrected_output_bits =
        pressure_correct_mix(v, correction_force, correction_gate_bits, correction_noise_bits);
    const dsp_real signal_2279 =
        fp_mul(v, dsp_state(v, STATE_HALF_RETURN_OUTPUT), dsp_coefficient(v, PARAMETER_COMPLEMENT_RETURN_GAIN));
    const dsp_real signal_2282 =
        fp_mul(v, dsp_state(v, STATE_COMPLEMENT_WAVEGUIDE_RETURN), dsp_coefficient(v, PARAMETER_HALF_RETURN_MIX));
    const dsp_real signal_2285 = fp_mul(v, dsp_state(v, STATE_DRIVER_SIGNAL), dsp_parameter(v, 0x7b));
    const dsp_real signal_2288 = fp_mul(v, dsp_state(v, STATE_DRIVER_SIGNAL), dsp_parameter(v, 0x78));
    const dsp_real signal_2289 = fp_add(v, signal_2279, signal_2282);
    const dsp_real signal_2291 = fp_add(v, signal_2285, dsp_state(v, STATE_COMPLEMENT_RETURN_MIX));
    const dsp_real signal_2293 = fp_add(v, signal_2288, dsp_state(v, STATE_PRIMARY_RETURN_OUTPUT));
    uint32_t word_2294 = (uint32_t)(fp_bits(v, signal_2289, 4));
    const int predicate_2305 = !flushes(word_2294);
    uint32_t word_2314;
    if (predicate_2305) {
        word_2314 = word_2294;
    } else {
        const int predicate_2306 = (word_2294 == 0x0);
        uint32_t word_2310;
        if (predicate_2306) {
            word_2310 = word_2294;
        } else {
            word_2310 = 0x0;
        }
        word_2314 = word_2310;
    }
    uint32_t word_2319 = (uint32_t)(fp_bits(v, signal_2291, 4));
    const int predicate_2330 = !flushes(word_2319);
    uint32_t word_2339;
    if (predicate_2330) {
        word_2339 = word_2319;
    } else {
        const int predicate_2331 = (word_2319 == 0x0);
        uint32_t word_2335;
        if (predicate_2331) {
            word_2335 = word_2319;
        } else {
            word_2335 = 0x0;
        }
        word_2339 = word_2335;
    }
    dsp_store(v, 0xc0093ddc, (uint32_t)(fp_bits(v, signal_2293, 4)), 4);
    uint32_t word_2345 = (uint32_t)(dsp_load(v, 0xc0093ddc, 4));
    if (!!flushes(word_2345)) {
        if (!(word_2345 == 0x0)) {
            dsp_store(v, 0xc0093ddc, 0x0, 4);
        }
    }
    const dsp_real signal_2368 = fp_from_bits(v, corrected_output_bits, 4);
    uint32_t word_2369 = (uint32_t)(dsp_load(v, 0xc0093ddc, 4));
    waveguide_write(v, BANK_PRIMARY, word_1968, word_2339);
    waveguide_write(v, BANK_SECONDARY, word_1968, word_2369);
    waveguide_write(v, BANK_AUXILIARY, word_1968, word_2314);
    return signal_2368;
}

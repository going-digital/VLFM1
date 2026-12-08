static FMPM_DSP_RAM_CODE uint32_t feed_clip_word(struct fmpm_dsp *v, uint32_t bits)
{
    return within_unit(bits)
               ? bits
               : (uint32_t)dsp_constantBits(v, (bits & 0x80000000) ? CONSTANT_CLIP_MIN : CONSTANT_CLIP_MAX);
}

static FMPM_DSP_RAM_CODE uint32_t pressure_gate_word(struct fmpm_dsp *v)
{
    const uint32_t previous = (uint32_t)dsp_stateBits(v, STATE_PRESSURE_GATE_PHASE);
    const uint32_t step = (uint32_t)dsp_stateBits(v, STATE_PRESSURE_GATE_STEP);
    const dsp_real sum = fp_add(v, fp_from_bits(v, previous, 4), fp_from_bits(v, step, 4));
    uint32_t bits = (uint32_t)fp_bits(v, sum, 4);
#ifdef FMPM_EXPERIMENTAL_DSP
    // Yamaha rounds exact cancellation down to negative zero. The gate tests its sign bit.
    const uint32_t sign = UINT32_C(0x80000000);
    if (bits == 0 && ((previous ^ step) == sign || (previous | step) == sign))
        bits = sign;
#endif
    return feed_clip_word(v, bits);
}

static FMPM_DSP_RAM_CODE uint32_t feed_clip_flushed(struct fmpm_dsp *v, uint32_t bits)
{
    if (within_unit(bits))
        return flushes(bits) ? 0 : bits;
    return feed_clip_word(v, bits);
}

static FMPM_DSP_RAM_CODE dsp_real feed_clip_value(struct fmpm_dsp *v, dsp_real live)
{
#ifdef FMPM_COMPENSATED_DSP
    /* The directed word store changes at most one binary32 encoding.
     * Only values adjacent to the clip boundary need the stored word. */
    if (((uint32_t)(live >> 32) & UINT32_C(0x7fffffff)) < UINT32_C(0x3f7fffff))
        return live;
#endif
    uint32_t bits = (uint32_t)(fp_bits(v, live, 4));
    if (within_unit(bits))
        return live;
#ifndef FMPM_COMPENSATED_DSP
    (void)fp_bits(v, live, 4);
#endif
    return dsp_constant(v, ((bits & 0x80000000) ? CONSTANT_CLIP_MIN : CONSTANT_CLIP_MAX));
}

#ifndef FMPM_COMPENSATED_DSP
static FMPM_DSP_RAM_CODE void feed_store(struct fmpm_dsp *v, uint32_t state, dsp_real live)
{
    dsp_storeState(v, state, (uint32_t)(fp_bits(v, live, 4)), 4);
}
#endif

static FMPM_DSP_RAM_CODE dsp_real feed_commit_clipped(struct fmpm_dsp *v, uint32_t state, dsp_real live)
{
#ifdef FMPM_COMPENSATED_DSP
    uint32_t bits = (uint32_t)fp_bits(v, live, 4);
    if (within_unit(bits)) {
        dsp_storeState(v, state, bits, 4);
        return live;
    }
    bits = feed_clip_word(v, bits);
    dsp_storeState(v, state, bits, 4);
    return fp_from_bits(v, bits, 4);
#else
    feed_store(v, state, live);
    uint32_t bits = (uint32_t)(dsp_stateBits(v, state));
    if (within_unit(bits))
        return live;
    feed_store(v, state, live); // Repeated capture is visible to fixed backends.
    dsp_storeState(v, state, feed_clip_word(v, bits), 4);
    return dsp_state(v, state);
#endif
}

static FMPM_DSP_RAM_CODE void feed_store_clipped(struct fmpm_dsp *v, uint32_t state, dsp_real live)
{
#ifdef FMPM_COMPENSATED_DSP
    dsp_storeState(v, state, feed_clip_word(v, (uint32_t)fp_bits(v, live, 4)), 4);
#else
    feed_store(v, state, live);
    uint32_t bits = (uint32_t)(dsp_stateBits(v, state));
    if (!within_unit(bits))
        dsp_storeState(v, state, feed_clip_word(v, bits), 4);
#endif
}

static FMPM_DSP_RAM_CODE void feed_store_flushed(struct fmpm_dsp *v, uint32_t state, dsp_real live)
{
#ifdef FMPM_COMPENSATED_DSP
    uint32_t bits = (uint32_t)fp_bits(v, live, 4);
    dsp_storeState(v, state, flushes(bits) ? 0 : bits, 4);
#else
    feed_store(v, state, live);
    uint32_t bits = (uint32_t)(dsp_stateBits(v, state));
    if (flushes(bits) && bits != 0)
        dsp_storeState(v, state, 0, 4);
#endif
}

static FMPM_DSP_RAM_CODE struct pressure_inputs pressure_prepare(struct fmpm_dsp *v, uint32_t extra_pressure_bits,
                                               uint32_t return_drive_bits)
{
    const dsp_real pressure_source = fp_mul(v, dsp_state(v, STATE_PREVIOUS_PRESSURE_DRIVE),
                                          dsp_coefficient(v, PARAMETER_PRESSURE_SOURCE_SCALE));
    const dsp_real shape_force =
        fp_mul(v, dsp_state(v, STATE_FRESH_PRESSURE_SHAPE), dsp_coefficient(v, PARAMETER_SHAPE_FORCE_GAIN));
    const dsp_real gate_control = dsp_state(v, STATE_PRESSURE_GATE_CONTROL);
    const dsp_real input_pressure = fp_mul(v, pressure_source, dsp_coefficient(v, PARAMETER_PRESSURE_INPUT_GAIN));
    const dsp_real old_slit = dsp_state(v, STATE_SLIT_RESPONSE);
    const dsp_real gated_force = fp_mul(v, gate_control, dsp_coefficient(v, PARAMETER_GATE_FORCE_GAIN));
    const dsp_real pressure_with_return = fp_add(v, input_pressure, fp_from_bits(v, extra_pressure_bits, 4));
    const dsp_real old_slit_position = fp_mul(v, old_slit, dsp_state(v, STATE_PARENT_LOOKUP_SCALE));
    const dsp_real shape_offset =
        fp_mul(v, dsp_state(v, STATE_FRESH_PRESSURE_SHAPE), dsp_coefficient(v, PARAMETER_SHAPE_BIAS_GAIN));
    struct clip_result bounded_pressure = clip_live(v, pressure_with_return);
    const dsp_real live_pressure = bounded_pressure.live;
    uint32_t pressure_bits = bounded_pressure.bits;
    const dsp_real reed_pressure = fp_mul(v, live_pressure, dsp_coefficient(v, PARAMETER_PRESSURE_LEVEL_TO_REED));
    uint32_t old_slit_position_bits = (uint32_t)(fp_bits(v, old_slit_position, 4));
    const dsp_real force_error = fp_sub(v, reed_pressure, fp_from_bits(v, return_drive_bits, 4));
    const dsp_real shape_bias = fp_add(v, shape_offset, dsp_coefficient(v, PARAMETER_PRESSURE_BIAS));
    const dsp_real return_error =
        fp_sub(v, fp_from_bits(v, return_drive_bits, 4), fp_from_bits(v, pressure_bits, 4));
    const dsp_real bounded_force = feed_commit_clipped(v, STATE_PRESSURE_FORCE, force_error);
    const dsp_real shape_minus_force = fp_sub(v, shape_force, bounded_force);
    const dsp_real bounded_return_error = feed_clip_value(v, return_error);
    const dsp_real graham_argument =
        fp_mul(v, bounded_return_error, dsp_coefficient(v, PARAMETER_GRAHAM_FUNCTION_ARGUMENT));
    const dsp_real reed_drive = fp_add(v, shape_minus_force, gated_force);
    const dsp_real slit_scale =
        scale_power_of_two(v, dsp_coefficient(v, PARAMETER_REED_TO_SLIT_GAIN), CONSTANT_DOUBLE_SCALE, 2.0f);
    const uint32_t reed_drive_bits = feed_clip_flushed(v, (uint32_t)(fp_bits(v, reed_drive, 4)));
    const dsp_real residual_argument = scale_power_of_two(v, graham_argument, CONSTANT_NONLINEAR_SCALE, 16.0f);
    const dsp_real parent_pressure_position =
        scale_delay(v, fp_from_bits(v, old_slit_position_bits, 4));
    return (struct pressure_inputs){.reed_drive_bits = reed_drive_bits,
                                    .parent_pressure_position = parent_pressure_position,
                                    .residual_argument = residual_argument,
                                    .shape_bias = shape_bias,
                                    .slit_scale = slit_scale};
}

static FMPM_DSP_RAM_CODE void pressure_update_shape(struct fmpm_dsp *v, struct pressure_inputs pressure_inputs,
                                  uint32_t reed_output_bits)
{
    const uint32_t bounded_reed_bits = feed_clip_flushed(v, reed_output_bits);
    const dsp_real residual_position =
        scale_delay(v, clip_live(v, pressure_inputs.residual_argument).live);
    const dsp_real reed_plus_bias = fp_add(v, pressure_inputs.shape_bias, fp_from_bits(v, bounded_reed_bits, 4));
    const dsp_real shape_argument_scale =
        scale_power_of_two(v, dsp_coefficient(v, PARAMETER_SHAPE_ARGUMENT_GAIN), CONSTANT_NONLINEAR_SCALE, 16.0f);
    const dsp_real bounded_reed_plus_bias = feed_clip_value(v, reed_plus_bias);
    const dsp_real slit_candidate = fp_mul(v, pressure_inputs.slit_scale, bounded_reed_plus_bias);
    uint32_t residual_integer = (uint32_t)(fp_integer(v, residual_position, 4));
    const dsp_real residual_whole = fp_from_int(signed32(residual_integer));
    const dsp_real current_slit = feed_commit_clipped(v, STATE_SLIT_RESPONSE, slit_candidate);
    const dsp_real shape_argument = fp_mul(v, shape_argument_scale, current_slit);
    const dsp_real residual_fraction = fp_sub(v, residual_position, residual_whole);
    const dsp_real scaled_reed =
        fp_mul(v, fp_from_bits(v, bounded_reed_bits, 4), dsp_coefficient(v, PARAMETER_REED_TO_SLIT_GAIN));
    const dsp_real bounded_shape_argument = feed_clip_value(v, shape_argument);
    const dsp_real shape_position = scale_delay(v, bounded_shape_argument);
    uint32_t residual_lookup_index = pressure_index(PRESSURE_RESIDUAL, residual_integer);
    uint32_t shape_lookup_offset = (uint32_t)(fp_integer(v, shape_position, 4));
    const struct pressure_result pressure_lookup =
        pressure_residual_shape(v, residual_lookup_index, residual_fraction, shape_lookup_offset);
    dsp_storeState(v, STATE_FRESH_PRESSURE_SHAPE, pressure_lookup.fresh_shape_bits, 4);
    dsp_storeState(v, STATE_SHAPE_OUTPUT_SNAPSHOT, pressure_lookup.fresh_shape_bits, 4);
    const dsp_real reed_output = scale_power_of_two(v, scaled_reed, CONSTANT_DOUBLE_SCALE, 2.0f);
    const dsp_real shape_with_offset =
        fp_add(v, pressure_lookup.fresh_shape, dsp_coefficient(v, PARAMETER_SHAPE_OUTPUT_BIAS));
    dsp_storeState(v, STATE_PRESSURE_RESIDUAL_SNAPSHOT,
                   (uint32_t)(fp_bits(v, pressure_lookup.residual_pressure, 4)), 4);
    const dsp_real pressure_product = fp_mul(v, shape_with_offset, pressure_lookup.residual_pressure);
    feed_store_clipped(v, STATE_REED_OUTPUT_SNAPSHOT, reed_output);
    feed_store_clipped(v, STATE_PRESSURE_PRODUCT, pressure_product);
}

static FMPM_DSP_RAM_CODE uint32_t pressure_correct_mix(struct fmpm_dsp *v, dsp_real force, uint32_t gate_bits, uint32_t noise_bits)
{
    (void)(uint32_t)(fp_bits(v, force, 4));
    uint32_t pressure_product_bits = (uint32_t)(dsp_stateBits(v, STATE_PRESSURE_PRODUCT));
    const dsp_real lookup_argument = fp_sub(v, dsp_coefficient(v, PARAMETER_PRESSURE_BIAS), force);
    const dsp_real modulated_pressure =
        fp_mul(v, fp_from_bits(v, noise_bits, 4), fp_from_bits(v, pressure_product_bits, 4));
    const dsp_real gate_control = fp_from_bits(v, gate_bits, 4);
    const dsp_real bounded_lookup_argument = feed_clip_value(v, lookup_argument);
    const dsp_real lookup_position = scale_delay(v, bounded_lookup_argument);
    const dsp_real scaled_return = dsp_state(v, STATE_SCALED_WAVEGUIDE_RETURN);
    const dsp_real slit_mix = fp_mul(v, gate_control, dsp_coefficient(v, PARAMETER_GATE_OUTPUT_GAIN));
    uint32_t parent_pressure_index =
        pressure_index(PRESSURE_PARENT_PRESSURE, (uint32_t)(fp_integer(v, lookup_position, 4)));
    const dsp_real parent_pressure = pressure_value(v, parent_pressure_index);
    const dsp_real first_history = dsp_state(v, STATE_PRESSURE_DC_FIRST);
    const dsp_real first_error = fp_sub(v, parent_pressure, first_history);
    const dsp_real modulation_mix =
        fp_mul(v, modulated_pressure, dsp_coefficient(v, PARAMETER_MODULATED_PRESSURE_GAIN));
    const dsp_real primary_mix =
        fp_mul(v, dsp_state(v, STATE_PRIMARY_RETURN_OUTPUT), dsp_coefficient(v, PARAMETER_WAVEGUIDE_OUTPUT_MIX));
    const dsp_real first_output = feed_clip_value(v, first_error);
    const dsp_real second_history = dsp_state(v, STATE_PRESSURE_DC_SECOND);
    const dsp_real second_error = fp_sub(v, first_output, second_history);
    const dsp_real first_rate = dsp_coefficient(v, PARAMETER_PRESSURE_CORRECTION_STEP);
    const dsp_real first_step = fp_mul(v, first_error, first_rate);
    const dsp_real excitation_mix = fp_add(v, modulation_mix, slit_mix);
    const dsp_real scaled_return_mix =
        fp_mul(v, scaled_return, dsp_coefficient(v, PARAMETER_SCALED_RETURN_OUTPUT_MIX));
    const dsp_real second_output = feed_clip_value(v, second_error);
    const dsp_real corrected_pressure = fp_mul(v, second_output, dsp_coefficient(v, PARAMETER_POST_CORRECTION_GAIN));
    const dsp_real waveguide_mix = fp_add(v, primary_mix, scaled_return_mix);
    const dsp_real half_return = dsp_state(v, STATE_HALF_RETURN_OUTPUT);
    const dsp_real nonlinear_pressure = fp_mul(v, corrected_pressure, parent_pressure);
    const uint32_t waveguide_mix_bits = feed_clip_word(v, (uint32_t)(fp_bits(v, waveguide_mix, 4)));
    const dsp_real half_mix = fp_mul(v, half_return, dsp_coefficient(v, PARAMETER_HALF_RETURN_OUTPUT_MIX));
    dsp_storeState(v, STATE_NONLINEAR_PRESSURE_SNAPSHOT, (uint32_t)(fp_bits(v, nonlinear_pressure, 4)), 4);
    const dsp_real pressure_mix = fp_mul(v, nonlinear_pressure, dsp_coefficient(v, PARAMETER_PRESSURE_PRODUCT_GAIN));
    const dsp_real combined_waveguide = fp_add(v, half_mix, fp_from_bits(v, waveguide_mix_bits, 4));
    const dsp_real second_rate = dsp_coefficient(v, PARAMETER_PRESSURE_CORRECTION_STEP);
    const dsp_real second_step = fp_mul(v, second_error, second_rate);
    const dsp_real driver_candidate = fp_add(v, pressure_mix, excitation_mix);
    const dsp_real next_first_history = fp_add(v, first_step, dsp_state(v, STATE_PRESSURE_DC_FIRST));
    const dsp_real next_second_history = fp_add(v, second_step, dsp_state(v, STATE_PRESSURE_DC_SECOND));
    const dsp_real driver = feed_commit_clipped(v, STATE_DRIVER_SIGNAL, driver_candidate);
    const dsp_real driver_mix = fp_mul(v, driver, dsp_coefficient(v, PARAMETER_DRIVER_OUTPUT_MIX));
    feed_store_flushed(v, STATE_PRESSURE_DC_FIRST, next_first_history);
    const dsp_real mixed_output = fp_add(v, combined_waveguide, driver_mix);
    feed_store_flushed(v, STATE_PRESSURE_DC_SECOND, next_second_history);
    const uint32_t clipped_output_bits = feed_clip_word(v, (uint32_t)(fp_bits(v, mixed_output, 4)));
    uint32_t output_bits =
        !flushes(clipped_output_bits) ? clipped_output_bits : (uint32_t)(dsp_constantBits(v, CONSTANT_ZERO));
    dsp_storeState(v, STATE_TONE_OUTPUT, output_bits, 4);
    return output_bits;
}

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
    return dsp_constant(v, ((bits & 0x80000000) ? CONSTANT_CLIP_MIN : CONSTANT_CLIP_MAX));
}

static FMPM_DSP_RAM_CODE void feed_store(struct fmpm_dsp *v, uint32_t state, dsp_real live)
{
    dsp_storeState(v, state, (uint32_t)(fp_bits(v, live, 4)), 4);
}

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

#ifdef FMPM_COMPENSATED_DSP
/* Within the pressure table, all integer boundaries are representable in
 * binary32. Rounding a single operation cannot cross a boundary unless
 * it lands on that boundary. The compensated path handles those cases. */
static inline bool pressure_fractional_floor(float position, uint32_t *result)
{
    if ((float_bits(position) & UINT32_C(0x7fffffff)) >= UINT32_C(0x45000000))
        return false;
#if defined(FMPM_FM1) && !defined(PLAT_HOST)
    int32_t floor;
    __asm__ ("%0 = ftoi(%1) (floor)" : "=r"(floor) : "r"(position));
    if (position == (float)floor)
        return false;
    *result = (uint32_t)floor;
#else
    int32_t truncated = (int32_t)position;
    float boundary = (float)truncated;
    if (position == boundary)
        return false;
    *result = (uint32_t)truncated - (position < boundary);
#endif
    return true;
}
#endif

static FMPM_DSP_RAM_CODE __attribute__((noinline)) uint32_t pressure_parent_offset(
    struct fmpm_dsp *v, dsp_real old_slit, dsp_real scale)
{
#ifdef FMPM_COMPENSATED_DSP
    uint32_t offset;
    if (dsp_constantBits(v, CONSTANT_DELAY_LENGTH) == UINT32_C(0x45000000) &&
        pressure_fractional_floor((ds_hi(old_slit) * ds_hi(scale)) * 2048.0f, &offset))
        return offset;
#endif
    const dsp_real position = fp_mul(v, old_slit, scale);
    uint32_t stored = (uint32_t)fp_bits(v, position, 4);
    return fp_integer(v, scale_delay(v, fp_from_bits(v, stored, 4)), 4);
}

static FMPM_DSP_RAM_CODE __attribute__((noinline)) uint32_t pressure_correction_offset(
    struct fmpm_dsp *v, dsp_real bias, dsp_real force)
{
#ifdef FMPM_COMPENSATED_DSP
    float approximation = ds_hi(bias) - ds_hi(force);
    uint32_t offset;
    /* Leave space for directed rounding before the clip. */
    if ((float_bits(approximation) & UINT32_C(0x7fffffff)) <= UINT32_C(0x3f7f0000) &&
        dsp_constantBits(v, CONSTANT_DELAY_LENGTH) == UINT32_C(0x45000000) &&
        pressure_fractional_floor(approximation * 2048.0f, &offset))
        return offset;
#endif
    dsp_real exact = fp_sub(v, bias, force);
    return fp_integer(v, scale_delay(v, feed_clip_value(v, exact)), 4);
}

/* The recovered pressure LUT produces repeated Q15 shape words.
 * Memoize the original compensated terms against the full input tuple. */
static FMPM_DSP_RAM_CODE __attribute__((noinline)) struct fmpm_pressure_shape_entry *
pressure_shape_terms(struct fmpm_dsp *v)
{
    uint32_t shape = (uint32_t)dsp_stateBits(v, STATE_FRESH_PRESSURE_SHAPE);
    uint32_t force_gain = (uint32_t)(dsp_coefficient(v, PARAMETER_SHAPE_FORCE_GAIN) >> 32);
    uint32_t bias_gain = (uint32_t)(dsp_coefficient(v, PARAMETER_SHAPE_BIAS_GAIN) >> 32);
    uint32_t bias_offset = (uint32_t)(dsp_coefficient(v, PARAMETER_PRESSURE_BIAS) >> 32);
    unsigned slot = ((shape >> 15) ^ (shape >> 20) ^ (shape >> 24)) % FMPM_PRESSURE_MEMO_SLOTS;
    struct fmpm_pressure_shape_entry *memo = &v->shape_memo[slot];
    if (memo->valid && memo->shape == shape && memo->force_gain == force_gain &&
        memo->bias_gain == bias_gain && memo->bias_offset == bias_offset)
        return memo;
    dsp_real shape_value = fp_from_bits(v, shape, 4);
    memo->force = fp_mul(v, shape_value, fp_from_bits(v, force_gain, 4));
    dsp_real offset = fp_mul(v, shape_value, fp_from_bits(v, bias_gain, 4));
    memo->bias = fp_add(v, offset, fp_from_bits(v, bias_offset, 4));
    memo->shape = shape;
    memo->force_gain = force_gain;
    memo->bias_gain = bias_gain;
    memo->bias_offset = bias_offset;
    memo->valid = !v->failed;
    return memo;
}

static FMPM_DSP_RAM_CODE struct pressure_inputs pressure_prepare(struct fmpm_dsp *v, uint32_t extra_pressure_bits,
                                               uint32_t return_drive_bits)
{
    const dsp_real pressure_source = fp_mul(v, dsp_state(v, STATE_PREVIOUS_PRESSURE_DRIVE),
                                          dsp_coefficient(v, PARAMETER_PRESSURE_SOURCE_SCALE));
    const struct fmpm_pressure_shape_entry *shape = pressure_shape_terms(v);
    const dsp_real shape_force = shape->force;
    const dsp_real gate_control = dsp_state(v, STATE_PRESSURE_GATE_CONTROL);
    const dsp_real input_pressure = fp_mul(v, pressure_source, dsp_coefficient(v, PARAMETER_PRESSURE_INPUT_GAIN));
    const uint32_t old_slit = (uint32_t)dsp_stateBits(v, STATE_SLIT_RESPONSE);
    const dsp_real gated_force = fp_mul(v, gate_control, dsp_coefficient(v, PARAMETER_GATE_FORCE_GAIN));
    const dsp_real pressure_with_return = fp_add(v, input_pressure, fp_from_bits(v, extra_pressure_bits, 4));

    struct clip_result bounded_pressure = clip_live(v, pressure_with_return);
    const dsp_real live_pressure = bounded_pressure.live;
    uint32_t pressure_bits = bounded_pressure.bits;
    const dsp_real reed_pressure = fp_mul(v, live_pressure, dsp_coefficient(v, PARAMETER_PRESSURE_LEVEL_TO_REED));
    const dsp_real force_error = fp_sub(v, reed_pressure, fp_from_bits(v, return_drive_bits, 4));
    const dsp_real shape_bias = shape->bias;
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
    return (struct pressure_inputs){.reed_drive_bits = reed_drive_bits,
                                    .old_slit = old_slit,
                                    .residual_argument = residual_argument,
                                    .shape_bias = shape_bias,
                                    .slit_scale = slit_scale};
}

static FMPM_DSP_RAM_CODE __attribute__((noinline)) uint32_t pressure_shape_offset(
    struct fmpm_dsp *v, dsp_real gain, dsp_real slit)
{
#ifdef FMPM_COMPENSATED_DSP
    float approx = ds_hi(gain) * ds_hi(slit);
    uint32_t magnitude = float_bits(approx) & UINT32_C(0x7fffffff);
    if ((uint32_t)gain == 0 && magnitude <= UINT32_C(0x3f7f0000) &&
        dsp_constantBits(v, CONSTANT_DELAY_LENGTH) == UINT32_C(0x45000000)) {
        /* With a binary32 gain and a normalized compensated slit value,
         * the true product differs by at most two binary32 ULPs. Here
         * the scaled argument is below 2048, so a 1/1024 guard covers
         * that error at both integer edges. */
        float position = approx * 2048.0f;
        int32_t floor;
#if defined(FMPM_FM1) && !defined(PLAT_HOST)
        __asm__ ("%0 = ftoi(%1) (floor)" : "=r"(floor) : "r"(position));
#else
        floor = (int32_t)position;
        floor -= (float)floor > position;
#endif
        float fraction = position - (float)floor;
        if (fraction > 0x1p-10f && fraction < 1.0f - 0x1p-10f)
            return (uint32_t)floor;
    }
#endif
    dsp_real argument = fp_mul(v, gain, slit);
    return fp_integer(v, scale_delay(v, feed_clip_value(v, argument)), 4);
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
    const dsp_real residual_fraction = fp_sub(v, residual_position, residual_whole);
    uint32_t residual_lookup_index = pressure_index(PRESSURE_RESIDUAL, residual_integer);
    uint32_t shape_lookup_offset = pressure_shape_offset(v, shape_argument_scale, current_slit);
    const struct pressure_result pressure_lookup =
        pressure_residual_shape(v, residual_lookup_index, residual_fraction, shape_lookup_offset);
    dsp_storeState(v, STATE_FRESH_PRESSURE_SHAPE, pressure_lookup.fresh_shape_bits, 4);
    const unsigned mask = v->batch_output_mask;
    if (!mask || (mask & (1u << 5)))
        dsp_storeState(v, STATE_SHAPE_OUTPUT_SNAPSHOT, pressure_lookup.fresh_shape_bits, 4);
    const dsp_real shape_with_offset =
        fp_add(v, pressure_lookup.fresh_shape, dsp_coefficient(v, PARAMETER_SHAPE_OUTPUT_BIAS));
    if (!mask || (mask & (1u << 3)))
        dsp_storeState(v, STATE_PRESSURE_RESIDUAL_SNAPSHOT,
                       (uint32_t)(fp_bits(v, pressure_lookup.residual_pressure, 4)), 4);
    const dsp_real pressure_product = fp_mul(v, shape_with_offset, pressure_lookup.residual_pressure);
    if (!mask || (mask & (1u << 6))) {
        const dsp_real reed = fp_from_bits(v, bounded_reed_bits, 4);
        const dsp_real scaled = fp_mul(v, reed, dsp_coefficient(v, PARAMETER_REED_TO_SLIT_GAIN));
        const dsp_real out = scale_power_of_two(v, scaled, CONSTANT_DOUBLE_SCALE, 2.0f);
        feed_store_clipped(v, STATE_REED_OUTPUT_SNAPSHOT, out);
    }
    feed_store_clipped(v, STATE_PRESSURE_PRODUCT, pressure_product);
}

static FMPM_DSP_RAM_CODE __attribute__((noinline)) uint32_t pressure_output_mix(
    struct fmpm_dsp *v, const struct fmpm_pressure_output *output)
{
    const dsp_real primary = fp_mul(v, fp_from_bits(v, output->primary, 4), fp_from_bits(v, output->primary_gain, 4));
    const dsp_real scaled = fp_mul(v, fp_from_bits(v, output->scaled, 4), fp_from_bits(v, output->scaled_gain, 4));
    const dsp_real waveguide = fp_add(v, primary, scaled);
    const uint32_t waveguide_bits = feed_clip_word(v, (uint32_t)fp_bits(v, waveguide, 4));
    const dsp_real half = fp_mul(v, fp_from_bits(v, output->half, 4), fp_from_bits(v, output->half_gain, 4));
    const dsp_real combined = fp_add(v, half, fp_from_bits(v, waveguide_bits, 4));
    const dsp_real driver = fp_mul(v, output->driver, fp_from_bits(v, output->driver_gain, 4));
    const dsp_real mixed = fp_add(v, combined, driver);
    const uint32_t clipped = feed_clip_word(v, (uint32_t)fp_bits(v, mixed, 4));
    return flushes(clipped) ? (uint32_t)dsp_constantBits(v, CONSTANT_ZERO) : clipped;
}

static FMPM_DSP_RAM_CODE __attribute__((noinline)) dsp_real pressure_correction(
    struct fmpm_dsp *v, dsp_real force, dsp_real product_gain)
{
    uint32_t lookup_offset = pressure_correction_offset(v, dsp_coefficient(v, PARAMETER_PRESSURE_BIAS), force);
    const dsp_real parent = pressure_value(v, PRESSURE_PARENT_PRESSURE + lookup_offset);
    const dsp_real first = dsp_state(v, STATE_PRESSURE_DC_FIRST);
    const dsp_real second = dsp_state(v, STATE_PRESSURE_DC_SECOND);
    const dsp_real first_error = fp_sub(v, parent, first);
    const dsp_real second_error = fp_sub(v, feed_clip_value(v, first_error), second);
    const dsp_real rate = dsp_coefficient(v, PARAMETER_PRESSURE_CORRECTION_STEP);
    const dsp_real first_step = fp_mul(v, first_error, rate);
    const dsp_real second_step = fp_mul(v, second_error, rate);
    dsp_real pressure_mix = 0;
    const unsigned mask = v->batch_output_mask;
    if (product_gain || (mask ? (mask & (1u << 4)) != 0 :
                         (dsp_stateBits(v, 0xc0093dacu) == 4 || dsp_stateBits(v, 0xc0093db0u) == 4))) {
        const dsp_real corrected = fp_mul(v, feed_clip_value(v, second_error), dsp_coefficient(v, PARAMETER_POST_CORRECTION_GAIN));
        const dsp_real nonlinear = fp_mul(v, corrected, parent);
        dsp_storeState(v, STATE_NONLINEAR_PRESSURE_SNAPSHOT, (uint32_t)fp_bits(v, nonlinear, 4), 4);
        pressure_mix = fp_mul(v, nonlinear, product_gain);
    }
    feed_store_flushed(v, STATE_PRESSURE_DC_FIRST, fp_add(v, first_step, first));
    feed_store_flushed(v, STATE_PRESSURE_DC_SECOND, fp_add(v, second_step, second));
    return pressure_mix;
}

static FMPM_DSP_RAM_CODE uint32_t pressure_correct_mix(struct fmpm_dsp *v, dsp_real force, uint32_t gate_bits, uint32_t noise_bits)
{
    const dsp_real product = dsp_state(v, STATE_PRESSURE_PRODUCT);
    const dsp_real modulated = fp_mul(v, fp_from_bits(v, noise_bits, 4), product);
    const dsp_real slit = fp_mul(v, fp_from_bits(v, gate_bits, 4), dsp_coefficient(v, PARAMETER_GATE_OUTPUT_GAIN));
    const dsp_real modulation = fp_mul(v, modulated, dsp_coefficient(v, PARAMETER_MODULATED_PRESSURE_GAIN));
    const dsp_real excitation = fp_add(v, modulation, slit);
    const dsp_real gain = dsp_coefficient(v, PARAMETER_PRESSURE_PRODUCT_GAIN);
    const bool omit_dc = v->allow_dormant_history && v->dormant_dc && gain == 0 &&
        dsp_stateBits(v, 0xc0093a58u + 4u * PARAMETER_PRESSURE_PRODUCT_GAIN) == 0;
    const dsp_real correction = omit_dc ? 0 : pressure_correction(v, force, gain);
    const dsp_real driver = feed_commit_clipped(v, STATE_DRIVER_SIGNAL, fp_add(v, correction, excitation));
    struct fmpm_pressure_output local;
    struct fmpm_pressure_output *output = v->pressure_output ? v->pressure_output : &local;
    output->driver = driver;
    output->primary = (uint32_t)dsp_stateBits(v, STATE_PRIMARY_RETURN_OUTPUT);
    output->scaled = (uint32_t)dsp_stateBits(v, STATE_SCALED_WAVEGUIDE_RETURN);
    output->half = (uint32_t)dsp_stateBits(v, STATE_HALF_RETURN_OUTPUT);
    output->primary_gain = smooth_current(v, PARAMETER_WAVEGUIDE_OUTPUT_MIX);
    output->scaled_gain = smooth_current(v, PARAMETER_SCALED_RETURN_OUTPUT_MIX);
    output->half_gain = smooth_current(v, PARAMETER_HALF_RETURN_OUTPUT_MIX);
    output->driver_gain = smooth_current(v, PARAMETER_DRIVER_OUTPUT_MIX);
    if (v->pressure_output)
        return 0;
    uint32_t output_bits = pressure_output_mix(v, output);
    dsp_storeState(v, STATE_TONE_OUTPUT, output_bits, 4);
    return output_bits;
}

static FMPM_DSP_RAM_CODE void period_store(struct fmpm_dsp *v, uint32_t name, dsp_real value)
{
    dsp_storeState(v, name, (uint32_t)(fp_bits(v, value, 4)), 4);
}

static FMPM_DSP_RAM_CODE void clamp_period(struct fmpm_dsp *v, uint32_t name)
{
    uint32_t bits = (uint32_t)(dsp_stateBits(v, name));
    if (bits >= 0x3f800000) {
        uint32_t bounded = signed32(bits) < 0x3f800000 ? 0 : (uint32_t)(dsp_constantBits(v, CONSTANT_CLIP_MAX));
        dsp_storeState(v, name, bounded, 4);
    }
}

static FMPM_DSP_RAM_CODE void prepare_blended(struct fmpm_dsp *v)
{
#ifdef FMPM_COMPENSATED_DSP
#ifdef FMPM_FM1
    // The validated FM-1 smoother and coefficient writes track changes directly.
    if (v->blended_period_valid)
        return;
#else
    // The smoother has already committed the current coefficients for this frame.
    // The nine resulting period and blend words stay in DSP memory until this
    // function or the retained-period path writes them again.
    const uint32_t inputs[] = {
        (uint32_t)dsp_stateBits(v, 0xc00937c0u + 4 * PARAMETER_PERIOD_BASE_A),
        (uint32_t)dsp_stateBits(v, 0xc00937c0u + 4 * PARAMETER_PERIOD_FINE_A),
        (uint32_t)dsp_stateBits(v, 0xc00937c0u + 4 * PARAMETER_PERIOD_BASE_B),
        (uint32_t)dsp_stateBits(v, 0xc00937c0u + 4 * PARAMETER_PERIOD_FINE_B),
        (uint32_t)dsp_stateBits(v, 0xc00937c0u + 4 * PARAMETER_PRIMARY_PERIOD_RATIO_A),
        (uint32_t)dsp_stateBits(v, 0xc00937c0u + 4 * PARAMETER_PRIMARY_PERIOD_RATIO_B),
        (uint32_t)dsp_stateBits(v, 0xc00937c0u + 4 * PARAMETER_SCALED_PERIOD_RATIO_A),
        (uint32_t)dsp_stateBits(v, 0xc00937c0u + 4 * PARAMETER_SCALED_PERIOD_RATIO_B),
        (uint32_t)dsp_stateBits(v, 0xc00937c0u + 4 * PARAMETER_PERIOD_BLEND),
    };
    bool unchanged = v->blended_period_valid;
    for (unsigned i = 0; i < sizeof(inputs) / sizeof(inputs[0]); ++i)
        unchanged &= inputs[i] == v->blended_period_inputs[i];
    if (unchanged)
        return;
    memcpy(v->blended_period_inputs, inputs, sizeof(inputs));
#endif
    v->blended_period_valid = true;
#endif
    const dsp_real fine_a =
        fp_mul(v, dsp_coefficient(v, PARAMETER_PERIOD_FINE_A), dsp_constant(v, CONSTANT_Q15_STEP));
    const dsp_real fine_b =
        fp_mul(v, dsp_coefficient(v, PARAMETER_PERIOD_FINE_B), dsp_constant(v, CONSTANT_Q15_STEP));
    const dsp_real period_a = fp_add(v, fine_a, dsp_coefficient(v, PARAMETER_PERIOD_BASE_A));
    const dsp_real one = dsp_constant(v, CONSTANT_ONE);
    const dsp_real period_b = fp_add(v, fine_b, dsp_coefficient(v, PARAMETER_PERIOD_BASE_B));
    const dsp_real complement_weight = fp_sub(v, one, dsp_coefficient(v, PARAMETER_PERIOD_BLEND));
    const struct clip_result bounded_a = clip_live(v, period_a);
    const dsp_real primary_a = fp_mul(v, bounded_a.live, dsp_coefficient(v, PARAMETER_PRIMARY_PERIOD_RATIO_A));
    period_store(v, STATE_PERIOD_COMPLEMENT_WEIGHT, complement_weight);
    const struct clip_result bounded_b = clip_live(v, period_b);
    const dsp_real primary_b = fp_mul(v, bounded_b.live, dsp_coefficient(v, PARAMETER_PRIMARY_PERIOD_RATIO_B));
    period_store(v, STATE_PRIMARY_PERIOD_A, primary_a);
    period_store(v, STATE_PRIMARY_PERIOD_B, primary_b);
    const dsp_real half_a = fp_mul(v, fp_from_bits(v, bounded_a.bits, 4), dsp_constant(v, CONSTANT_HALF));
    const dsp_real half_b = fp_mul(v, fp_from_bits(v, bounded_b.bits, 4), dsp_constant(v, CONSTANT_HALF));
    const dsp_real stored_period_a = fp_from_bits(v, bounded_a.bits, 4);
    period_store(v, STATE_HALF_PERIOD_A, half_a);
    const dsp_real complement_a = fp_sub(v, half_a, dsp_state(v, STATE_PRIMARY_PERIOD_A));
    period_store(v, STATE_HALF_PERIOD_B, half_b);
    const dsp_real complement_b = fp_sub(v, half_b, dsp_state(v, STATE_PRIMARY_PERIOD_B));
    const dsp_real scaled_a = fp_mul(v, stored_period_a, dsp_coefficient(v, PARAMETER_SCALED_PERIOD_RATIO_A));
    period_store(v, STATE_COMPLEMENT_PERIOD_A, complement_a);
    clamp_period(v, STATE_COMPLEMENT_PERIOD_A);
    const dsp_real scaled_b =
        fp_mul(v, fp_from_bits(v, bounded_b.bits, 4), dsp_coefficient(v, PARAMETER_SCALED_PERIOD_RATIO_B));
    period_store(v, STATE_COMPLEMENT_PERIOD_B, complement_b);
    clamp_period(v, STATE_COMPLEMENT_PERIOD_B);
    period_store(v, STATE_SCALED_PERIOD_A, scaled_a);
    period_store(v, STATE_SCALED_PERIOD_B, scaled_b);
}

static FMPM_DSP_RAM_CODE void prepare_retained(struct fmpm_dsp *v)
{
    v->blended_period_valid = false;
    uint32_t retained_bits = (uint32_t)(dsp_stateBits(v, STATE_RETAINED_PERIOD));
    const dsp_real primary_b =
        fp_mul(v, fp_from_bits(v, retained_bits, 4), dsp_coefficient(v, PARAMETER_PRIMARY_PERIOD_RATIO_B));
    const dsp_real half_b = fp_mul(v, fp_from_bits(v, retained_bits, 4), dsp_constant(v, CONSTANT_HALF));
    period_store(v, STATE_PRIMARY_PERIOD_B, primary_b);
    const dsp_real retained = fp_from_bits(v, retained_bits, 4);
    period_store(v, STATE_HALF_PERIOD_B, half_b);
    const dsp_real complement_b = fp_sub(v, half_b, primary_b);
    const dsp_real scaled_b = fp_mul(v, retained, dsp_coefficient(v, PARAMETER_SCALED_PERIOD_RATIO_B));
    const dsp_real complement_weight =
        fp_sub(v, dsp_constant(v, CONSTANT_ONE), dsp_coefficient(v, PARAMETER_PERIOD_BLEND));
    period_store(v, STATE_COMPLEMENT_PERIOD_B, complement_b);
    clamp_period(v, STATE_COMPLEMENT_PERIOD_B);
    period_store(v, STATE_SCALED_PERIOD_B, scaled_b);
    period_store(v, STATE_PERIOD_COMPLEMENT_WEIGHT, complement_weight);
}

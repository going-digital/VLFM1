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

#if defined(FMPM_COMPENSATED_DSP) && defined(FMPM_FM1) && FMPM_TONE_OPTIMISATIONS
static bool same_period_inputs(const uint32_t a[4], const uint32_t b[4])
{
    return ((a[0] ^ b[0]) | (a[1] ^ b[1]) | (a[2] ^ b[2]) | (a[3] ^ b[3])) == 0;
}

static FMPM_DSP_RAM_CODE __attribute__((noinline)) void prepare_period_lane(
    struct fmpm_dsp *v, const uint32_t input[4], unsigned offset)
{
    const dsp_real fine = scale_power_of_two(v, fp_from_bits(v, input[1], 4),
                                             CONSTANT_Q15_STEP, 0x1p-15f);
    const dsp_real period = fp_add(v, fine, fp_from_bits(v, input[0], 4));
    const struct clip_result bounded = clip_live(v, period);
    const dsp_real primary = fp_mul(v, bounded.live, fp_from_bits(v, input[2], 4));
    const uint32_t primary_bits = (uint32_t)fp_bits(v, primary, 4);
    const dsp_real stored = fp_from_bits(v, bounded.bits, 4);
    const dsp_real half = scale_power_of_two(v, stored, CONSTANT_HALF, 0.5f);
    const dsp_real complement = fp_sub(v, half, fp_from_bits(v, primary_bits, 4));
    const dsp_real scaled = fp_mul(v, stored, fp_from_bits(v, input[3], 4));
    dsp_storeState(v, STATE_PRIMARY_PERIOD_A + offset, primary_bits, 4);
    period_store(v, STATE_HALF_PERIOD_A + offset, half);
    period_store(v, STATE_COMPLEMENT_PERIOD_A + offset, complement);
    clamp_period(v, STATE_COMPLEMENT_PERIOD_A + offset);
    period_store(v, STATE_SCALED_PERIOD_A + offset, scaled);
}

/* The two period lanes read only current coefficients and the constant
 * bank. A moving coefficient invalidates the combined cache but need not
 * invalidate the other lane. Equal input words share all four results. */
static FMPM_DSP_RAM_CODE void prepare_blended(struct fmpm_dsp *v)
{
    if (v->blended_period_valid)
        return;
    v->blended_period_valid = true;
    const dsp_real weight = fp_sub(v, dsp_constant(v, CONSTANT_ONE),
                                   dsp_coefficient(v, PARAMETER_PERIOD_BLEND));
    period_store(v, STATE_PERIOD_COMPLEMENT_WEIGHT, weight);
    uint32_t inputs[2][4];
    for (unsigned lane = 0; lane < 2; ++lane) {
        unsigned offset = lane * 8;
        uint32_t *input = inputs[lane];
        input[0] = smooth_current(v, PARAMETER_PERIOD_BASE_A + 2 * lane);
        input[1] = smooth_current(v, PARAMETER_PERIOD_FINE_A + 2 * lane);
        input[2] = smooth_current(v, PARAMETER_PRIMARY_PERIOD_RATIO_A + lane);
        input[3] = smooth_current(v, PARAMETER_SCALED_PERIOD_RATIO_A + lane);
        if (v->period_lanes_valid && same_period_inputs(input, v->period_inputs[lane]))
            continue;
        v->period_inputs[lane][0] = input[0];
        v->period_inputs[lane][1] = input[1];
        v->period_inputs[lane][2] = input[2];
        v->period_inputs[lane][3] = input[3];
        if (lane && same_period_inputs(input, inputs[0])) {
            dsp_storeState(v, STATE_PRIMARY_PERIOD_B, dsp_stateBits(v, STATE_PRIMARY_PERIOD_A), 4);
            dsp_storeState(v, STATE_HALF_PERIOD_B, dsp_stateBits(v, STATE_HALF_PERIOD_A), 4);
            dsp_storeState(v, STATE_COMPLEMENT_PERIOD_B, dsp_stateBits(v, STATE_COMPLEMENT_PERIOD_A), 4);
            dsp_storeState(v, STATE_SCALED_PERIOD_B, dsp_stateBits(v, STATE_SCALED_PERIOD_A), 4);
        } else {
            prepare_period_lane(v, input, offset);
        }
    }
    v->period_lanes_valid = true;
}
#else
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

#endif

static FMPM_DSP_RAM_CODE void prepare_retained(struct fmpm_dsp *v)
{
    v->blended_period_valid = false;
#if FMPM_TONE_OPTIMISATIONS
    v->period_lanes_valid = false;
#endif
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

static FMPM_DSP_RAM_CODE void return_store(struct fmpm_dsp *v, uint32_t name, dsp_real live)
{
    dsp_storeState(v, name, (uint32_t)(fp_bits(v, live, 4)), 4);
}

static FMPM_DSP_RAM_CODE dsp_real return_lowpass(struct fmpm_dsp *v, uint32_t name, dsp_real live)
{
    uint32_t bits = (uint32_t)fp_bits(v, live, 4);
    if (flushes(bits) && bits != 0) {
        dsp_storeState(v, name, 0, 4);
        return dsp_constant(v, CONSTANT_ZERO);
    }
    dsp_storeState(v, name, bits, 4);
    return live;
}

static FMPM_DSP_RAM_CODE dsp_real return_mix(struct fmpm_dsp *v, dsp_real live)
{
    uint32_t bits = (uint32_t)fp_bits(v, live, 4);
    if (within_unit(bits)) {
        dsp_storeState(v, STATE_COMPLEMENT_RETURN_MIX, bits, 4);
        return live;
    }
    uint32_t bounded =
        (uint32_t)dsp_constantBits(v, ((bits & 0x80000000) ? CONSTANT_CLIP_MIN : CONSTANT_CLIP_MAX));
    dsp_storeState(v, STATE_COMPLEMENT_RETURN_MIX, bounded, 4);
    return fp_from_bits(v, bounded, 4);
}

static FMPM_DSP_RAM_CODE uint32_t return_process(struct fmpm_dsp *v, uint32_t primary_bits, uint32_t half_period_bits)
{
#ifdef FMPM_COMPENSATED_DSP
    const dsp_real next_half_lowpass = fp_lowpass_word(
        v, half_period_bits, (uint32_t)dsp_stateBits(v, STATE_HALF_RETURN_LOWPASS),
        (uint32_t)dsp_stateBits(v, 0xc00937c0u + 4u * PARAMETER_HALF_RETURN_LOWPASS_STEP));
    const dsp_real next_primary_lowpass = fp_lowpass_word(
        v, primary_bits, (uint32_t)dsp_stateBits(v, STATE_PRIMARY_RETURN_LOWPASS),
        (uint32_t)dsp_stateBits(v, 0xc00937c0u + 4u * PARAMETER_PRIMARY_RETURN_LOWPASS_STEP));
    const dsp_real complement = fp_mul(v, dsp_state(v, STATE_COMPLEMENT_WAVEGUIDE_RETURN),
                                       dsp_coefficient(v, PARAMETER_COMPLEMENT_RETURN_GAIN));
#else
    const dsp_real last_half = dsp_state(v, STATE_HALF_RETURN_LOWPASS);
    const dsp_real last_primary = dsp_state(v, STATE_PRIMARY_RETURN_LOWPASS);
    const dsp_real half_error = fp_sub(v, fp_from_bits(v, half_period_bits, 4), last_half);
    const dsp_real primary_error = fp_sub(v, fp_from_bits(v, primary_bits, 4), last_primary);
    const dsp_real half_step = fp_mul(v, half_error, dsp_coefficient(v, PARAMETER_HALF_RETURN_LOWPASS_STEP));
    const dsp_real complement_return = dsp_state(v, STATE_COMPLEMENT_WAVEGUIDE_RETURN);
    const dsp_real primary_step =
        fp_mul(v, primary_error, dsp_coefficient(v, PARAMETER_PRIMARY_RETURN_LOWPASS_STEP));
    const dsp_real next_half_lowpass = fp_add(v, half_step, last_half);
    const dsp_real complement = fp_mul(v, complement_return, dsp_coefficient(v, PARAMETER_COMPLEMENT_RETURN_GAIN));
    const dsp_real next_primary_lowpass = fp_add(v, primary_step, last_primary);
#endif
    const dsp_real half_lowpass = return_lowpass(v, STATE_HALF_RETURN_LOWPASS, next_half_lowpass);
    const dsp_real half_output = fp_mul(v, half_lowpass, dsp_coefficient(v, PARAMETER_HALF_RETURN_GAIN));
    const dsp_real primary_lowpass = return_lowpass(v, STATE_PRIMARY_RETURN_LOWPASS, next_primary_lowpass);
    const dsp_real primary_output = fp_mul(v, primary_lowpass, dsp_coefficient(v, PARAMETER_PRIMARY_RETURN_GAIN));
    return_store(v, STATE_HALF_RETURN_OUTPUT, half_output);
    const dsp_real half_mix = fp_mul(v, half_output, dsp_coefficient(v, PARAMETER_HALF_RETURN_MIX));
    return_store(v, STATE_PRIMARY_RETURN_OUTPUT, primary_output);
    const dsp_real primary_mix = fp_mul(v, primary_output, dsp_coefficient(v, PARAMETER_PRIMARY_RETURN_MIX));
    const dsp_real mixed_complement = return_mix(v, fp_add(v, complement, half_mix));
    uint32_t drive_bits = (uint32_t)(fp_bits(
        v,
        fp_add(v, primary_mix, fp_mul(v, mixed_complement, dsp_coefficient(v, PARAMETER_COMPLEMENT_RETURN_MIX))),
        4));
    return within_unit(drive_bits)
               ? drive_bits
               : (uint32_t)dsp_constantBits(v, (drive_bits & 0x80000000u) ? CONSTANT_CLIP_MIN : CONSTANT_CLIP_MAX);
}

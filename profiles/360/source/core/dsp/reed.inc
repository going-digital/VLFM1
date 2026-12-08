static inline dsp_real reed_retained(struct fmpm_dsp *v, dsp_real previous, dsp_real cutoff)
{
#ifdef FMPM_COMPENSATED_DSP
    uint32_t word = (uint32_t)(cutoff >> 32);
    uint32_t magnitude = (uint32_t)(previous >> 32) & UINT32_C(0x7fffffff);
    if ((uint32_t)cutoff == 0 && word - UINT32_C(0x38000000) <= UINT32_C(0x07800000) &&
        magnitude - UINT32_C(0x20000000) < UINT32_C(0x40000000)) {
        float coefficient = ds_hi(cutoff);
        float scaled = coefficient * 32768.0f;
        if ((float)(uint32_t)scaled == scaled) {
            /* A Q15 complement is exactly representable. The bounded
             * product and the compensated decay subtract both retain it. */
            return fp_mul(v, previous, ds(1.0f - coefficient, 0.0f));
        }
    }
#endif
    return fp_sub(v, previous, fp_mul(v, previous, cutoff));
}

static FMPM_DSP_RAM_CODE __attribute__((noinline)) dsp_real reed_parent(
    struct fmpm_dsp *v, uint32_t drive_bits, uint32_t old_slit, dsp_real output_gain)
{
    uint32_t lookup_offset = pressure_parent_offset(v, fp_from_bits(v, old_slit, 4), dsp_state(v, STATE_PARENT_LOOKUP_SCALE));
    const dsp_real cutoff = dsp_coefficient(v, PARAMETER_PARENT_REED_CUTOFF);
    uint32_t cutoff_word = (uint32_t)(cutoff >> 32);
    uint32_t lip_gain = (uint32_t)(dsp_coefficient(v, PARAMETER_PARENT_REED_LIP_COLLISION) >> 32);
    struct fmpm_parent_collision_entry *memo = &v->collision_memo[lookup_offset % FMPM_PRESSURE_MEMO_SLOTS];
    if (!memo->valid || memo->offset != lookup_offset || memo->cutoff != cutoff_word || memo->lip_gain != lip_gain) {
        dsp_real parent_pressure = pressure_value(v, PRESSURE_PARENT_PRESSURE + lookup_offset);
        dsp_real step = fp_mul(v, parent_pressure, cutoff);
        dsp_real collision_drive = scale_power_of_two(v, step, CONSTANT_NONLINEAR_SCALE, 16.0f);
        dsp_real bounded = clip_live(v, collision_drive).live;
        memo->collision = fp_mul(v, bounded, fp_from_bits(v, lip_gain, 4));
        memo->offset = lookup_offset;
        memo->cutoff = cutoff_word;
        memo->lip_gain = lip_gain;
        memo->valid = !v->failed;
    }
    const dsp_real parent_force =
        fp_mul(v, fp_from_bits(v, drive_bits, 4), dsp_coefficient(v, PARAMETER_FORCE_TO_PARENT_REED));
    const dsp_real previous = dsp_state(v, STATE_PARENT_REED_OUTPUT);
    const dsp_real retained_parent = reed_retained(v, previous, cutoff);
    const dsp_real parent_input = fp_mul(v, parent_force, cutoff);
    const dsp_real collision = memo->collision;
    const dsp_real driven_parent = fp_add(v, parent_input, retained_parent);
    const dsp_real parent_candidate = fp_add(v, driven_parent, collision);
    const dsp_real new_parent = commit_bounded(v, STATE_PARENT_REED_OUTPUT, parent_candidate);
    return fp_mul(v, new_parent, output_gain);
}

static FMPM_DSP_RAM_CODE uint32_t reed_process(struct fmpm_dsp *v, uint32_t drive_bits, uint32_t old_slit)
{
    const dsp_real child_force =
        fp_mul(v, fp_from_bits(v, drive_bits, 4), dsp_coefficient(v, PARAMETER_FORCE_TO_CHILD_REED));
    const dsp_real previous_velocity = dsp_state(v, STATE_CHILD_REED_VELOCITY);
    const dsp_real previous_displacement = dsp_state(v, STATE_CHILD_REED_DISPLACEMENT);
    const dsp_real frequency = dsp_coefficient(v, PARAMETER_CHILD_REED_FREQUENCY);
    const dsp_real damping_force =
        fp_mul(v, previous_velocity, dsp_coefficient(v, PARAMETER_CHILD_REED_DAMPING));
    const dsp_real damped_force = fp_sub(v, child_force, damping_force);
    const dsp_real restoring_force = fp_sub(v, damped_force, previous_displacement);
    const dsp_real bounded_force = clip_live(v, restoring_force).live;
    const dsp_real velocity_step = fp_mul(v, bounded_force, frequency);
    const dsp_real velocity_candidate = fp_add(v, velocity_step, previous_velocity);
    const dsp_real new_velocity = commit_bounded(v, STATE_CHILD_REED_VELOCITY, velocity_candidate);
    const dsp_real displacement_step = fp_mul(v, new_velocity, frequency);
    const dsp_real velocity_output = fp_mul(v, dsp_state(v, STATE_CHILD_REED_VELOCITY),
                                          dsp_coefficient(v, PARAMETER_CHILD_REED_VELOCITY_OUTPUT));
    const dsp_real displacement_candidate =
        fp_add(v, displacement_step, previous_displacement);
    const dsp_real new_displacement = commit_bounded(v, STATE_CHILD_REED_DISPLACEMENT, displacement_candidate);
    const dsp_real gain = dsp_coefficient(v, PARAMETER_PARENT_REED_OUTPUT_LEVEL);
    const bool omit_parent = v->allow_dormant_history && v->dormant_parent && gain == 0 &&
        dsp_stateBits(v, 0xc0093a58u + 4u * PARAMETER_PARENT_REED_OUTPUT_LEVEL) == 0;
    const dsp_real parent_output = omit_parent ? 0 : reed_parent(v, drive_bits, old_slit, gain);
    return (uint32_t)fp_bits(v,
        fp_add(v, fp_mul(v, new_displacement, dsp_coefficient(v, PARAMETER_CHILD_REED_DISPLACEMENT_OUTPUT)),
               fp_add(v, parent_output, velocity_output)), 4);
}

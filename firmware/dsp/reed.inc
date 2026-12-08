static FMPM_DSP_RAM_CODE uint32_t reed_process(struct fmpm_dsp *v, uint32_t drive_bits, dsp_real lookup_position)
{
    const dsp_real child_force =
        fp_mul(v, fp_from_bits(v, drive_bits, 4), dsp_coefficient(v, PARAMETER_FORCE_TO_CHILD_REED));
    const dsp_real damping_force =
        fp_mul(v, dsp_state(v, STATE_CHILD_REED_VELOCITY), dsp_coefficient(v, PARAMETER_CHILD_REED_DAMPING));
    const uint32_t lookup_index =
        pressure_index(PRESSURE_PARENT_PRESSURE, (uint32_t)(fp_integer(v, lookup_position, 4)));
    const dsp_real damped_force = fp_sub(v, child_force, damping_force);
    const uint32_t lookup_bits = pressure_bits(v, lookup_index);
    const dsp_real parent_pressure = fp_from_bits(v, lookup_bits, 4);
    const dsp_real parent_pressure_step =
        fp_mul(v, parent_pressure, dsp_coefficient(v, PARAMETER_PARENT_REED_CUTOFF));
    const dsp_real parent_force =
        fp_mul(v, fp_from_bits(v, drive_bits, 4), dsp_coefficient(v, PARAMETER_FORCE_TO_PARENT_REED));
    const dsp_real restoring_force = fp_sub(v, damped_force, dsp_state(v, STATE_CHILD_REED_DISPLACEMENT));
    const dsp_real collision_drive = scale_power_of_two(v, parent_pressure_step, CONSTANT_NONLINEAR_SCALE, 16.0f);
    const dsp_real parent_decay =
        fp_mul(v, dsp_state(v, STATE_PARENT_REED_OUTPUT), dsp_coefficient(v, PARAMETER_PARENT_REED_CUTOFF));
    const dsp_real bounded_force = clip_live(v, restoring_force).live;
    const dsp_real velocity_step = fp_mul(v, bounded_force, dsp_coefficient(v, PARAMETER_CHILD_REED_FREQUENCY));
    const dsp_real retained_parent = fp_sub(v, dsp_state(v, STATE_PARENT_REED_OUTPUT), parent_decay);
    const dsp_real parent_input = fp_mul(v, parent_force, dsp_coefficient(v, PARAMETER_PARENT_REED_CUTOFF));
    const dsp_real velocity_candidate = fp_add(v, velocity_step, dsp_state(v, STATE_CHILD_REED_VELOCITY));
    const dsp_real bounded_collision = clip_live(v, collision_drive).live;
    const dsp_real collision = fp_mul(v, bounded_collision, dsp_coefficient(v, PARAMETER_PARENT_REED_LIP_COLLISION));
    const dsp_real driven_parent = fp_add(v, parent_input, retained_parent);
    const dsp_real new_velocity = commit_bounded(v, STATE_CHILD_REED_VELOCITY, velocity_candidate);
    // Fresh live velocity advances displacement; the output tap below reads
    // the stored32 velocity. These two values must remain distinct.
    const dsp_real displacement_step = fp_mul(v, new_velocity, dsp_coefficient(v, PARAMETER_CHILD_REED_FREQUENCY));
    const dsp_real parent_candidate = fp_add(v, driven_parent, collision);
    const dsp_real velocity_output = fp_mul(v, dsp_state(v, STATE_CHILD_REED_VELOCITY),
                                          dsp_coefficient(v, PARAMETER_CHILD_REED_VELOCITY_OUTPUT));
    const dsp_real displacement_candidate =
        fp_add(v, displacement_step, dsp_state(v, STATE_CHILD_REED_DISPLACEMENT));
    const dsp_real new_parent = commit_bounded(v, STATE_PARENT_REED_OUTPUT, parent_candidate);
    const dsp_real parent_output = fp_mul(v, new_parent, dsp_coefficient(v, PARAMETER_PARENT_REED_OUTPUT_LEVEL));
    const dsp_real new_displacement = commit_bounded(v, STATE_CHILD_REED_DISPLACEMENT, displacement_candidate);
    return (uint32_t)(fp_bits(
        v,
        fp_add(v, fp_mul(v, new_displacement, dsp_coefficient(v, PARAMETER_CHILD_REED_DISPLACEMENT_OUTPUT)),
               fp_add(v, parent_output, velocity_output)),
        4));
}

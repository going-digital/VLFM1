#ifdef FMPM_EXPERIMENTAL_DSP
#ifndef FMPM_COMPENSATED_DSP
#include "noise_math.inc"
#endif
#if FMPM_Q31_NOISE
#include "noise_fixed.inc"
#endif

static FMPM_DSP_RAM_CODE struct generated_noise noise_generate(struct fmpm_dsp *v)
{
    uint64_t previous = dsp_load(v, STATE_NOISE_FEEDBACK, 8);
    uint32_t multiplier = (uint32_t)dsp_stateBits(v, 0xc00937c0u + 4 * PARAMETER_NOISE_FEEDBACK_MULTIPLIER);
    uint32_t offset = (uint32_t)dsp_stateBits(v, 0xc00937c0u + 4 * PARAMETER_NOISE_FEEDBACK_OFFSET);
    uint32_t gain = (uint32_t)dsp_stateBits(v, 0xc00937c0u + 4 * PARAMETER_NOISE_SOURCE_GAIN);
    if ((multiplier & 0x7fffffffu) > 0x3f800000u ||
        (offset & 0x7fffffffu) > 0x3f800000u || (gain & 0x7fffffffu) > 0x3f800000u) {
        v->failed = true;
        return (struct generated_noise){0};
    }
#if FMPM_Q31_NOISE
    uint32_t next = noise_q31_advance((uint32_t)previous, noise_q23_coefficient(multiplier),
                                     noise_q23_coefficient(offset));
    dsp_real live = fp_from_bits(v, float_bits(noise_q31_output((uint32_t)previous, gain)), 4);
    return (struct generated_noise){.source = live, .next_bits = next};
#else
    uint64_t affine = noise_add(noise_multiply(previous, multiplier), noise_widen(offset));
    uint64_t source = noise_multiply(previous, gain);
#ifdef FMPM_COMPENSATED_DSP
    dsp_real live = fp_from_bits(v, source, 8);
#else
    dsp_real live = float_from_bits(noise_narrow(source));
#endif
    return (struct generated_noise){.source = live, .next_bits = noise_wrap(affine)};
#endif
}
#else
static FMPM_DSP_RAM_CODE struct generated_noise noise_generate(struct fmpm_dsp *v)
{
    const dsp_real feedback = fp_mul(v, dsp_fload(v, STATE_NOISE_FEEDBACK, 8),
                                   dsp_coefficient(v, PARAMETER_NOISE_FEEDBACK_MULTIPLIER));
    const dsp_real affine = fp_add(v, feedback, dsp_coefficient(v, PARAMETER_NOISE_FEEDBACK_OFFSET));
    const dsp_real source =
        fp_mul(v, dsp_fload(v, STATE_NOISE_FEEDBACK, 8), dsp_coefficient(v, PARAMETER_NOISE_SOURCE_GAIN));
    const dsp_real scaled = fp_mul(v, affine, dsp_fload(v, 0xc0094d98, 8)); // 16.0, mutable image constant
    const uint64_t snapshot = fp_bits(v, scaled, 8);
    const dsp_real half_scaled = fp_mul(v, scaled, dsp_fload(v, 0xc0094db0, 8)); // 0.5
    const dsp_real centered = fp_add(v, half_scaled, dsp_fload(v, 0xc0094db0, 8));
    const dsp_real turns = (dsp_real)(signed32((uint32_t)(fp_integer(v, centered, 4))));
    const dsp_real correction = fp_mul(v, turns, dsp_fload(v, 0xc0094db8, 8)); // 2.0
    const dsp_real wrapped = fp_sub(v, fp_from_bits(v, snapshot, 8), correction);
    return (struct generated_noise){.source = source, .next_bits = fp_bits(v, wrapped, 8)};
}
#endif

static FMPM_DSP_RAM_CODE struct gated_noise noise_gate(struct fmpm_dsp *v, uint64_t candidate, dsp_real filtered)
{
    const int reset = dsp_stateBits(v, STATE_NOISE_RESET_GATE) != 0;
    const dsp_real level = fp_mul(v, filtered, dsp_coefficient(v, PARAMETER_BREATH_NOISE_LEVEL));
    if (reset)
        dsp_storeState(v, STATE_NOISE_RESET_GATE, 0, 4);
    return (struct gated_noise){.level = level, .next_bits = reset ? 0 : candidate};
}

static FMPM_DSP_RAM_CODE void noise_commit(struct fmpm_dsp *v, uint64_t bits)
{
    dsp_storeState(v, STATE_NOISE_FEEDBACK, (uint32_t)(bits), 4);
    dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce3cu), bits >> 32, 4);
}

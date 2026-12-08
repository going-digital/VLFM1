/* The Yamaha oscillator folds 16 * (state * feedback + offset) into
 * [-1, 1). A wrapping Q31 word does the same fold without a binary64
 * significand, exponent or normalization. Coefficients are Q23 to retain
 * every factory Q15 setting exactly. */
static inline int32_t noise_q23_coefficient(uint32_t word)
{
    return (int32_t)(float_from_bits(word) * 0x1p23f);
}

static FMPM_DSP_RAM_CODE __attribute__((noinline)) uint32_t noise_q31_advance(
    uint32_t previous, int32_t feedback, int32_t offset)
{
    uint64_t product = (uint64_t)((int64_t)signed32(previous) * feedback);
    return (uint32_t)(product >> 19) + ((uint32_t)offset << 12);
}

static inline float noise_q31_output(uint32_t state, uint32_t gain)
{
    return ((float)signed32(state) * 0x1p-31f) * float_from_bits(gain);
}

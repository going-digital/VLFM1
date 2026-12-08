/* Fractional-delay taps. Return paths have different cursor advances. */
#define BANK_PRIMARY 0xc0094dc8u
#define BANK_SECONDARY 0xc0096dc8u
#define BANK_AUXILIARY 0xc0098dc8u
#define BANK_FOURTH DSP_PIPE_WAVEGUIDE
enum { WAVEGUIDE_SAMPLES = 2048 };
enum waveguide_path { PATH_PRIMARY, PATH_HALF_PERIOD, PATH_COMPLEMENT, PATH_SCALED };

/* Tap reads only use these four banks and wrap the sample index before
 * forming the address. Check the full span, including the last word. */
#define WAVEGUIDE_BANK_FITS(bank) \
    ((bank) >= 0xc0000000u + FMPM_DSP_START && ((bank) - FMPM_DSP_START) % sizeof(uint32_t) == 0 && \
     (bank) + WAVEGUIDE_SAMPLES * sizeof(uint32_t) <= 0xc0000000u + FMPM_DSP_END)
_Static_assert(WAVEGUIDE_BANK_FITS(BANK_PRIMARY) && WAVEGUIDE_BANK_FITS(BANK_SECONDARY) &&
               WAVEGUIDE_BANK_FITS(BANK_AUXILIARY) && WAVEGUIDE_BANK_FITS(BANK_FOURTH),
               "Waveguide banks must be aligned inside DSP memory");
#undef WAVEGUIDE_BANK_FITS

static const struct {
    uint32_t bank, period_a, period_b, advance;
} taps[] = {
    {BANK_PRIMARY, STATE_PRIMARY_PERIOD_A, STATE_PRIMARY_PERIOD_B, 1},
    {BANK_AUXILIARY, STATE_HALF_PERIOD_A, STATE_HALF_PERIOD_B, 2},
    {BANK_SECONDARY, STATE_COMPLEMENT_PERIOD_A, STATE_COMPLEMENT_PERIOD_B, 1},
    {BANK_SECONDARY, STATE_SCALED_PERIOD_A, STATE_SCALED_PERIOD_B, 1},
};

static inline dsp_real waveguide_read(struct fmpm_dsp *v, uint32_t bank, uint32_t index)
{
    uint32_t address = bank + (index & (WAVEGUIDE_SAMPLES - 1u)) * 4;
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    const void *word = v->memory + (address - (0xc0000000u + FMPM_DSP_START));
    uint32_t bits;
    __builtin_memcpy(&bits, __builtin_assume_aligned(word, sizeof(bits)), sizeof(bits));
    return fp_from_bits(v, bits, 4);
#else
    return dsp_fload(v, address, 4);
#endif
}

static FMPM_DSP_RAM_CODE dsp_real waveguide_interpolate(struct fmpm_dsp *v, uint32_t bank, uint32_t cursor, uint32_t period)
{
    uint32_t whole;
    dsp_real fraction;
#ifdef FMPM_COMPENSATED_DSP
#if FMPM_TONE_OPTIMISATIONS
    unsigned fixed_shift = 0;
    uint32_t numerator = 0;
    if (period - UINT32_C(0x3a000000) < UINT32_C(0x05800000) &&
        dsp_constantBits(v, CONSTANT_DELAY_LENGTH) == UINT32_C(0x45000000)) {
        /* Decode the sample offset and fractional numerator directly. */
        fixed_shift = 139u - (period >> 23);
        const uint32_t mantissa = UINT32_C(0x00800000) | (period & UINT32_C(0x007fffff));
        whole = mantissa >> fixed_shift;
        numerator = mantissa & ((UINT32_C(1) << fixed_shift) - 1u);
        fraction = 0;
    } else
#endif
    if (period <= UINT32_C(0x3f800000) && dsp_constantBits(v, CONSTANT_DELAY_LENGTH) == UINT32_C(0x45000000)) {
        // Positive binary32 periods scale exactly by 2048. The scaled value
        // and its nonzero whole part differ by less than a factor of two, so
        // subtracting them is exact in binary32. A zero whole part is exact too.
        float scaled = float_from_bits(period) * 2048.0f;
        whole = (int32_t)scaled;
        fraction = ds(scaled - (float)(int32_t)whole, 0.0f);
    } else
#endif
    {
        dsp_real delay = scale_delay(v, fp_from_bits(v, period, 4));
        whole = fp_integer(v, delay, 4);
        fraction = fp_sub(v, delay, fp_from_int(signed32(whole)));
    }
    uint32_t index = cursor + whole;
    dsp_real base = waveguide_read(v, bank, index);
    dsp_real neighbor = waveguide_read(v, bank, index + 1);
#ifdef FMPM_COMPENSATED_DSP
#if FMPM_TONE_OPTIMISATIONS
    if (numerator) {
        uint32_t from = (uint32_t)(base >> 32), to = (uint32_t)(neighbor >> 32);
        if (((from ^ to) >> 23) == 0 && (((from >> 23) & 255u) - 64u < 128u))
            return from == to ? base : fp_mix_fraction_words(to, from, numerator, fixed_shift);
        fraction = ds((float)numerator * float_from_bits((127u - fixed_shift) << 23), 0.0f);
    }
#endif
    /* Each tap contains a binary32 word. At an integral position the
     * interpolation returns the base word if the difference is finite. */
    if (fraction == 0 && base >> 32 != UINT32_C(0x80000000) &&
        ((base >> 32) & UINT32_C(0x7fffffff)) < UINT32_C(0x5f800000) &&
        ((neighbor >> 32) & UINT32_C(0x7fffffff)) < UINT32_C(0x5f800000))
        return base;
#endif
    return fp_add(v, fp_mul(v, fraction, fp_sub(v, neighbor, base)), base);
}

#if defined(FMPM_COMPENSATED_DSP) && FMPM_TONE_OPTIMISATIONS
static inline bool waveguide_q15_normal(dsp_real value)
{
    uint32_t high = (uint32_t)(value >> 32) & UINT32_C(0x7fffffff);
    uint32_t low = (uint32_t)value & UINT32_C(0x7fffffff);
    return high - UINT32_C(0x20000000) < UINT32_C(0x40000000) &&
           (low == 0 || low - UINT32_C(0x10000000) < UINT32_C(0x50000000));
}
#endif

static inline __attribute__((always_inline)) dsp_real waveguide_blended(struct fmpm_dsp *v, enum waveguide_path path)
{
    uint32_t cursor = (uint32_t)dsp_stateBits(v, STATE_SAMPLE_CURSOR) + taps[path].advance;
    uint32_t period_a = (uint32_t)dsp_stateBits(v, taps[path].period_a);
    uint32_t period_b = (uint32_t)dsp_stateBits(v, taps[path].period_b);
    dsp_real a = waveguide_interpolate(v, taps[path].bank, cursor, period_a);
    // Identical taps read the same samples, but still use both blend weights.
    dsp_real b = a;
    if (period_a != period_b)
        b = waveguide_interpolate(v, taps[path].bank, cursor, period_b);
    dsp_real left = dsp_state(v, STATE_PERIOD_COMPLEMENT_WEIGHT);
    dsp_real right = dsp_coefficient(v, PARAMETER_PERIOD_BLEND);
#ifdef FMPM_COMPENSATED_DSP
    /* Interpolation returns normalized compensated values. At an endpoint,
     * unit multiplication and addition of a finite zero-weight tap leave
     * the chosen normal value intact, with a canonical zero residual. */
    if ((left == ds(1.0f, 0.0f) && right == 0) ||
        (left == 0 && right == ds(1.0f, 0.0f))) {
        dsp_real selected = left ? a : b;
        const uint32_t min = UINT32_C(0x1f800000), span = UINT32_C(0x40000000);
        uint32_t magnitude = (uint32_t)(selected >> 32) & UINT32_C(0x7fffffff);
        if (magnitude - min < span && finite_float(ds_hi(a)) && finite_float(ds_lo(a)) &&
            finite_float(ds_hi(b)) && finite_float(ds_lo(b)))
            return ds(ds_hi(selected), ds_lo(selected) + 0.0f);
    }
#if FMPM_TONE_OPTIMISATIONS
    /* Downward-rounded smoothing can settle one word short of
     * Q15 full scale. Both residual weights are powers of two, so
     * two exact subtractions recover the dominant product error. */
    const bool power_of_two_tail =
        (left == ds(0x1p-15f, 0.0f) && right == ds(0x1.fffcp-1f, 0.0f)) ||
        (left == ds(0x1p-14f, 0.0f) && right == ds(0x1.fff8p-1f, 0.0f));
    if (power_of_two_tail && waveguide_q15_normal(a) && waveguide_q15_normal(b)) {
        const float minor_weight = ds_hi(left), major_weight = ds_hi(right);
        const float main = ds_hi(b);
        const float product = main * major_weight;
        const float error = (main - product) - main * minor_weight;
        const dsp_real major = ds_renormalize(product, error + (ds_lo(b) * major_weight + 0.0f));
        const dsp_real minor = ds_renormalize(ds_hi(a) * minor_weight, ds_lo(a) * minor_weight + 0.0f);
        return fp_add(v, minor, major);
    }
#endif
#endif
    return fp_add(v, fp_mul(v, a, left), fp_mul(v, b, right));
}

static FMPM_DSP_RAM_CODE dsp_real waveguide_single_bits(struct fmpm_dsp *v, enum waveguide_path path, uint32_t bits)
{
    uint32_t cursor = (uint32_t)dsp_stateBits(v, STATE_SAMPLE_CURSOR) + taps[path].advance;
    return waveguide_interpolate(v, taps[path].bank, cursor, bits);
}

static FMPM_DSP_RAM_CODE dsp_real waveguide_single(struct fmpm_dsp *v, enum waveguide_path path)
{
    return waveguide_single_bits(v, path, (uint32_t)dsp_stateBits(v, taps[path].period_b));
}

static FMPM_DSP_RAM_CODE dsp_real waveguide_fourth_mix(struct fmpm_dsp *v)
{
    uint32_t cursor = (uint32_t)dsp_stateBits(v, STATE_SAMPLE_CURSOR);
    uint32_t period = (uint32_t)dsp_stateBits(v, 0xc00937c0u + 4 * 0x1a);
    dsp_real mix = dsp_parameter(v, 0x61);
    dsp_real retain = fp_sub(v, dsp_constant(v, CONSTANT_ONE), mix);
    dsp_real sample = waveguide_interpolate(v, BANK_FOURTH, cursor, period);
    return fp_add(v, fp_mul(v, retain, dsp_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce24u), 4)), fp_mul(v, sample, mix));
}

static FMPM_DSP_RAM_CODE void waveguide_write(struct fmpm_dsp *v, uint32_t bank, uint32_t offset, uint64_t bits)
{
    dsp_store(v, bank + offset, bits, 4);
}

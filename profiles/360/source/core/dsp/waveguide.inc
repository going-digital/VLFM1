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

#define WAVEGUIDE_MEMORY_BASE (0xc0000000u + FMPM_DSP_START)
#define WAVEGUIDE_OFFSET(address) ((address) - WAVEGUIDE_MEMORY_BASE)
#define WAVEGUIDE_PERIOD_FITS(address) \
    (WAVEGUIDE_OFFSET(address) <= FMPM_DSP_END - FMPM_DSP_START - 12 && \
     WAVEGUIDE_OFFSET(address) <= UINT16_MAX && (WAVEGUIDE_OFFSET(address) & 3u) == 0)
_Static_assert(WAVEGUIDE_PERIOD_FITS(STATE_PRIMARY_PERIOD_A) &&
               WAVEGUIDE_PERIOD_FITS(STATE_HALF_PERIOD_A) &&
               WAVEGUIDE_PERIOD_FITS(STATE_COMPLEMENT_PERIOD_A) &&
               WAVEGUIDE_PERIOD_FITS(STATE_SCALED_PERIOD_A),
               "Tap period pairs fit the aligned DSP memory");
_Static_assert(STATE_PRIMARY_PERIOD_B == STATE_PRIMARY_PERIOD_A + 8 &&
               STATE_HALF_PERIOD_B == STATE_HALF_PERIOD_A + 8 &&
               STATE_COMPLEMENT_PERIOD_B == STATE_COMPLEMENT_PERIOD_A + 8 &&
               STATE_SCALED_PERIOD_B == STATE_SCALED_PERIOD_A + 8,
               "Each B tap is two words after its A tap");

static const struct {
    uint32_t bank;
    uint16_t period_offset;
    uint8_t advance;
} taps[]
#if !defined(PLAT_HOST) && defined(FMPM_RENDER_PIPELINE)
    __attribute__((section(".data.waveguide_taps")))
#endif
    = {
    {BANK_PRIMARY, WAVEGUIDE_OFFSET(STATE_PRIMARY_PERIOD_A), 1},
    {BANK_AUXILIARY, WAVEGUIDE_OFFSET(STATE_HALF_PERIOD_A), 2},
    {BANK_SECONDARY, WAVEGUIDE_OFFSET(STATE_COMPLEMENT_PERIOD_A), 1},
    {BANK_SECONDARY, WAVEGUIDE_OFFSET(STATE_SCALED_PERIOD_A), 1},
};

static DSP_INLINE uint32_t waveguide_period(struct fmpm_dsp *v, enum waveguide_path path, bool lane_b)
{
    unsigned offset = taps[path].period_offset + (lane_b ? 8u : 0u);
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    uint32_t bits;
    const void *source = __builtin_assume_aligned(v->memory + offset, sizeof(bits));
    __builtin_memcpy(&bits, source, sizeof(bits));
    return bits;
#else
    return (uint32_t)dsp_stateBits(v, WAVEGUIDE_MEMORY_BASE + offset);
#endif
}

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
    unsigned fixed_shift = 0;
    uint32_t numerator = 0;
    if (period - UINT32_C(0x3a000000) < UINT32_C(0x05800000) &&
        dsp_constantBits(v, CONSTANT_DELAY_LENGTH) == UINT32_C(0x45000000)) {
        /* Decode the integer position and significand fraction without
         * converting to and from binary32 at the tap boundary. */
        fixed_shift = 139u - (period >> 23);
        const uint32_t mantissa = UINT32_C(0x00800000) | (period & UINT32_C(0x007fffff));
        whole = mantissa >> fixed_shift;
        numerator = mantissa & ((UINT32_C(1) << fixed_shift) - 1u);
        fraction = 0;
    } else if (period <= UINT32_C(0x3f800000) && dsp_constantBits(v, CONSTANT_DELAY_LENGTH) == UINT32_C(0x45000000)) {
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
    if (numerator) {
        uint32_t from = (uint32_t)(base >> 32), to = (uint32_t)(neighbor >> 32);
        if (((from ^ to) >> 23) == 0 && (((from >> 23) & 255u) - 64u < 128u))
            return from == to ? base : fp_mix_fraction_words(to, from, numerator, fixed_shift);
        fraction = ds((float)numerator * float_from_bits((127u - fixed_shift) << 23), 0.0f);
    }
#if FMPM_NOISE_WORKER
    if ((uint32_t)((base | neighbor) >> 32) << 1 == 0 && finite_float(ds_hi(fraction)))
        return 0;
#endif
    /* Each tap contains a binary32 word. At an integral position the
     * interpolation returns the base word if the difference is finite. */
    if (fraction == 0 && base >> 32 != UINT32_C(0x80000000) &&
        ((base >> 32) & UINT32_C(0x7fffffff)) < UINT32_C(0x5f800000) &&
        ((neighbor >> 32) & UINT32_C(0x7fffffff)) < UINT32_C(0x5f800000))
        return base;
#endif
#ifdef FMPM_COMPENSATED_DSP
    const uint32_t a = (uint32_t)(base >> 32);
    const uint32_t b = (uint32_t)(neighbor >> 32);
    const uint32_t am = a & UINT32_C(0x7fffffff), bm = b & UINT32_C(0x7fffffff);
    /* Same-sign normal samples within a factor of two subtract exactly.
     * The signed power-of-two boundaries of the device's FPU are avoided. */
    if (((a ^ b) >> 31) == 0 &&
        am - UINT32_C(0x10000000) < UINT32_C(0x4f800000) &&
        am + UINT32_C(0x00800000) >= bm && bm + UINT32_C(0x00800000) >= am) {
        if (a == b && finite_float(ds_hi(fraction)) && finite_float(ds_lo(fraction)))
            return base;
        dsp_real delta = ds(ds_hi(neighbor) - ds_hi(base), 0.0f);
        return fp_add(v, fp_mul(v, fraction, delta), base);
    }
#endif
    return fp_add(v, fp_mul(v, fraction, fp_sub(v, neighbor, base)), base);
}

#ifdef FMPM_COMPENSATED_DSP
static inline bool waveguide_bounded_words(struct fmpm_dsp *v, uint32_t bank, uint32_t index, uint32_t period, bool producer)
{
#if FMPM_TONE_OPTIMISATIONS
    /* Main delay words originate in a cleared ring and all subsequent
     * writes pass waveguide_write. Read individual words only once some
     * write has exceeded the safe interpolation bound. */
    if (producer && v->bounded_waveguides)
        return true;
#endif
    index += (uint32_t)(int32_t)(float_from_bits(period) * 2048.0f);
    uint32_t a = (uint32_t)(waveguide_read(v, bank, index) >> 32);
    uint32_t b = (uint32_t)(waveguide_read(v, bank, index + 1) >> 32);
    return (a & UINT32_C(0x7fffffff)) < UINT32_C(0x5f800000) &&
           (b & UINT32_C(0x7fffffff)) < UINT32_C(0x5f800000);
}
#if FMPM_TONE_OPTIMISATIONS
static inline bool waveguide_q15_normal(dsp_real value)
{
    uint32_t high = (uint32_t)(value >> 32) & UINT32_C(0x7fffffff);
    uint32_t low = (uint32_t)value & UINT32_C(0x7fffffff);
    return high - UINT32_C(0x20000000) < UINT32_C(0x40000000) &&
           (low == 0 || low - UINT32_C(0x10000000) < UINT32_C(0x50000000));
}
#endif
#endif

#if defined(FMPM_COMPENSATED_DSP) && FMPM_TONE_OPTIMISATIONS
/* The samples are binary32 words on a common significand grid. Decode
 * each sub-sample delay on that same grid and keep the interpolation in
 * integer arithmetic. Near a stored-word boundary use the original
 * compensated calculation, including its intermediate rounding. */
static FMPM_DSP_RAM_CODE __attribute__((noinline)) bool waveguide_fixed_blend(
    struct fmpm_dsp *v, uint32_t bank, uint32_t cursor, uint32_t a_period, uint32_t b_period,
    unsigned minor_shift, uint32_t *word)
{
    const uint32_t min_period = UINT32_C(0x3a000000), max_period = UINT32_C(0x3f800000);
    if (a_period - min_period > max_period - min_period ||
        b_period - min_period > max_period - min_period)
        return false;
    if (dsp_constantBits(v, CONSTANT_DELAY_LENGTH) != UINT32_C(0x45000000))
        return false;
    const float ad = float_from_bits(a_period) * 2048.0f;
    const float bd = float_from_bits(b_period) * 2048.0f;
    const unsigned ai = (unsigned)ad, bi = (unsigned)bd;
    const uint32_t a0 = (uint32_t)(waveguide_read(v, bank, cursor + ai) >> 32);
    const uint32_t a1 = (uint32_t)(waveguide_read(v, bank, cursor + ai + 1u) >> 32);
    const uint32_t b0 = (uint32_t)(waveguide_read(v, bank, cursor + bi) >> 32);
    const uint32_t b1 = (uint32_t)(waveguide_read(v, bank, cursor + bi + 1u) >> 32);
    const uint32_t exponent = b0 & UINT32_C(0x7f800000);
    if ((b1 ^ b0) >> 23 || exponent - UINT32_C(0x20000000) >= UINT32_C(0x3f800000))
        return false;
    /* A binary32 delay >= 1 has at most 23 fractional bits. Each
     * interpolation product fits in a signed 47-bit accumulator. */
    const float a_fraction = ad - (float)ai;
    const int32_t bf = (int32_t)((bd - (float)bi) * 0x1p23f);
    const int32_t bm = signed32(b1 - b0);
    uint64_t bp;
#if defined(FMPM_FM1) && !defined(PLAT_HOST)
    __asm__("%0 = %1 * %2 (s)" : "=&r"(bp) : "r"(bm), "r"(bf));
#else
    bp = (uint64_t)((int64_t)bm * bf);
#endif
    if (((a0 ^ b0) | (a1 ^ b0)) >> 23) {
        /* B still has an exact fixed-point interpolation. Only A is
         * approximated. Its error contributes at most one part in
         * 16384. Work in B's word units so we can test the boundary. */
        const uint32_t limit = (b0 & UINT32_C(0x7fffffff)) + UINT32_C(0x01800000);
        if ((a0 & UINT32_C(0x7fffffff)) > limit || (a1 & UINT32_C(0x7fffffff)) > limit)
            return false;
        const uint32_t b_word = b0 + (uint32_t)(bp >> 23);
        const float a_start = float_from_bits(a0), a_end = float_from_bits(a1);
        const float a_sample = a_start + a_fraction * (a_end - a_start);
        const uint32_t scale_bits = (uint32_t)(277u - (exponent >> 23) - minor_shift) << 23;
        const float scale = float_from_bits(scale_bits | (b0 & UINT32_C(0x80000000)));
        const float correction = (a_sample - float_from_bits(b_word)) * scale;
        int32_t nearest;
#if defined(FMPM_FM1) && !defined(PLAT_HOST)
        __asm__("%0 = ftoi(%1) (floor)" : "=r"(nearest) : "r"(correction));
#else
        nearest = (int32_t)correction;
        nearest -= (float)nearest > correction;
#endif
        const float remainder = (float)((uint32_t)bp & UINT32_C(0x7fffff)) * 0x1p-23f;
        float fraction = (correction - (float)nearest) + remainder;
        const bool carry = fraction >= 1.0f;
        fraction -= (float)carry;
        uint32_t candidate = b_word + (uint32_t)nearest + carry + (b0 >> 31);
        if (fraction <= 0x1p-7f || fraction >= 1.0f - 0x1p-7f || (candidate ^ b0) >> 23)
            return false;
        *word = candidate;
        return true;
    }
    const int32_t af = (int32_t)(a_fraction * 0x1p23f);
    const int32_t am = signed32(a1 - a0);
    uint64_t ap;
#if defined(FMPM_FM1) && !defined(PLAT_HOST)
    __asm__("%0 = %1 * %2 (s)" : "=&r"(ap) : "r"(am), "r"(af));
#else
    ap = (uint64_t)((int64_t)am * af);
#endif
    const uint64_t difference = ((uint64_t)signed32(a0 - b0) << 23) + ap - bp;
    const uint64_t sign = (uint64_t)0 - (difference >> 63);
    const uint64_t fixed = bp + ((difference >> minor_shift) | (sign << (64u - minor_shift)));
    const uint32_t fractional = (uint32_t)fixed & UINT32_C(0x7fffff);
    /* The shift discards less than one fixed-point unit. A margin of
     * 512 such units also covers the compensated operations' roundoff. */
    if (fractional - 512u >= (1u << 23) - 1024u)
        return false;
    /* IEEE negative values ascend by magnitude, so downward rounding
     * increases their significand when there is a fractional tail. */
    *word = b0 + (uint32_t)(fixed >> 23) + (b0 >> 31);
    return true;
}

/* The small tap is weighted by at most 2^-14. With both ring words within
 * eight times the main value, the rounding in the binary32 interpolation
 * and the correction contributes less than 2^-30 of the main magnitude.
 * At a word boundary use the compensated path to preserve the DSP store. */
static FMPM_DSP_RAM_CODE __attribute__((noinline)) bool waveguide_narrow_blend(
    struct fmpm_dsp *v, uint32_t bank, uint32_t cursor, uint32_t period,
    dsp_real main, float weight, uint32_t *word)
{
    uint32_t magnitude = (uint32_t)(main >> 32) & UINT32_C(0x7fffffff);
    if (period > UINT32_C(0x3f800000) ||
        magnitude - UINT32_C(0x2f800000) >= UINT32_C(0x20000000) ||
        !finite_float(ds_lo(main)) ||
        dsp_constantBits(v, CONSTANT_DELAY_LENGTH) != UINT32_C(0x45000000))
        return false;

    float delay = float_from_bits(period) * 2048.0f;
    unsigned whole = (unsigned)delay;
    uint32_t a = (uint32_t)(waveguide_read(v, bank, cursor + whole) >> 32);
    uint32_t z = (uint32_t)(waveguide_read(v, bank, cursor + whole + 1u) >> 32);
    uint32_t limit = magnitude + UINT32_C(0x01800000);
    if ((a & UINT32_C(0x7fffffff)) > limit || (z & UINT32_C(0x7fffffff)) > limit)
        return false;

    const float first = float_from_bits(a), second = float_from_bits(z);
    const float small = first + (delay - (float)whole) * (second - first);
    const float high = ds_hi(main);
    const float adjustment = ds_lo(main) + (small - high) * weight;
    const float rounded = high + adjustment;
    const float residual = adjustment - (rounded - high);
    if ((float_bits(residual) & UINT32_C(0x7fffffff)) <= float_bits(float_from_bits(magnitude) * 0x1p-30f))
        return false;
    *word = (uint32_t)fp_bits(v, ds(rounded, residual), 4);
    return true;
}
#endif

static FMPM_DSP_RAM_CODE __attribute__((noinline)) uint32_t waveguide_blended_word(
    struct fmpm_dsp *v, enum waveguide_path path, uint32_t cursor, bool producer)
{
    cursor += taps[path].advance;
    uint32_t period_a = waveguide_period(v, path, false);
    uint32_t period_b = waveguide_period(v, path, true);
#ifdef FMPM_COMPENSATED_DSP
    dsp_real left = dsp_state(v, STATE_PERIOD_COMPLEMENT_WEIGHT);
    dsp_real right = dsp_coefficient(v, PARAMETER_PERIOD_BLEND);
    const uint32_t bank = taps[path].bank;
    if ((left == ds(1.0f, 0.0f) && right == 0) ||
        (left == 0 && right == ds(1.0f, 0.0f))) {
        const uint32_t unused = left ? period_b : period_a;
        const uint32_t chosen = left ? period_a : period_b;
        if (unused != chosen && unused <= UINT32_C(0x3f800000) &&
            dsp_constantBits(v, CONSTANT_DELAY_LENGTH) == UINT32_C(0x45000000)) {
            /* Bounded source words and a finite unit fractional delay
             * also bound the zero-weight tap. */
            if (waveguide_bounded_words(v, bank, cursor, unused, producer)) {
                dsp_real selected = waveguide_interpolate(v, bank, cursor, chosen);
                const uint32_t mag = (uint32_t)(selected >> 32) & UINT32_C(0x7fffffff);
                if (mag - UINT32_C(0x1f800000) < UINT32_C(0x40000000) &&
                    finite_float(ds_lo(selected)))
                    return (uint32_t)fp_bits(v, ds(ds_hi(selected), ds_lo(selected) + 0.0f), 4);
            }
        }
    }
#endif
#if defined(FMPM_COMPENSATED_DSP) && FMPM_TONE_OPTIMISATIONS
    const bool narrow_blend =
        (left == ds(0x1p-15f, 0.0f) && right == ds(0x1.fffcp-1f, 0.0f)) ||
        (left == ds(0x1p-14f, 0.0f) && right == ds(0x1.fff8p-1f, 0.0f));
    bool b_ready = narrow_blend && period_a != period_b;
    dsp_real b;
    if (b_ready) {
        uint32_t narrowed;
        unsigned minor_shift = left == ds(0x1p-15f, 0.0f) ? 15u : 14u;
        if (waveguide_fixed_blend(v, bank, cursor, period_a, period_b, minor_shift, &narrowed))
            return narrowed;
        b = waveguide_interpolate(v, bank, cursor, period_b);
        if (waveguide_narrow_blend(v, bank, cursor, period_a, b, ds_hi(left), &narrowed))
            return narrowed;
    }
    dsp_real a = waveguide_interpolate(v, bank, cursor, period_a);
#ifdef FMPM_PATCH_ZX0
    if (period_a == period_b && ds_hi(right) >= 0.5f && ds_hi(right) <= 1.0f &&
        left == ds(1.0f - ds_hi(right), 0.0f)) {
        /* These weights sum exactly to one. Away from a word boundary,
         * the compensated blend keeps the same downward-rounded word. */
        const uint32_t magnitude = (uint32_t)(a >> 32) & UINT32_C(0x7fffffff);
        const uint32_t residual = (uint32_t)a & UINT32_C(0x7fffffff);
        const uint32_t exponent = magnitude & UINT32_C(0x7f800000);
        if (magnitude - UINT32_C(0x20000000) < UINT32_C(0x40000000) &&
            residual >= exponent - (38u << 23) && residual < UINT32_C(0x7f800000))
            return (uint32_t)fp_bits(v, a, 4);
    }
#endif
    if (!b_ready)
        b = period_a == period_b ? a : waveguide_interpolate(v, bank, cursor, period_b);
#else
    dsp_real a = waveguide_interpolate(v, taps[path].bank, cursor, period_a);
    // Identical taps read the same samples, but still use both blend weights.
    dsp_real b = a;
    if (period_a != period_b)
        b = waveguide_interpolate(v, taps[path].bank, cursor, period_b);
#endif
#ifndef FMPM_COMPENSATED_DSP
    dsp_real left = dsp_state(v, STATE_PERIOD_COMPLEMENT_WEIGHT);
    dsp_real right = dsp_coefficient(v, PARAMETER_PERIOD_BLEND);
#else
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
            return (uint32_t)fp_bits(v, ds(ds_hi(selected), ds_lo(selected) + 0.0f), 4);
    }
#if FMPM_TONE_OPTIMISATIONS
    /* The Q15 full-scale blend can settle one word short of its target
     * under downward-rounded smoothing. Both residual weights are powers
     * of two. Recover the dominant product error with two exact subtractions. */
    if (narrow_blend && waveguide_q15_normal(a) && waveguide_q15_normal(b)) {
        const float minor_weight = ds_hi(left), major_weight = ds_hi(right);
        const float main = ds_hi(b);
        const float product = main * major_weight;
        const float error = (main - product) - main * minor_weight;
        const dsp_real major = ds_renormalize(product, error + (ds_lo(b) * major_weight + 0.0f));
        const dsp_real minor = ds_renormalize(ds_hi(a) * minor_weight, ds_lo(a) * minor_weight + 0.0f);
        return (uint32_t)fp_bits(v, fp_add(v, minor, major), 4);
    }
#endif
#endif
    return (uint32_t)fp_bits(v, fp_add(v, fp_mul(v, a, left), fp_mul(v, b, right)), 4);
}

#if FMPM_NOISE_WORKER
#define WAVEGUIDE_FALLBACK UINT32_C(0x7fc00000)

/* A finite unit-weight tap has the same stored value as the full mix.
 * Zero is canonical because the compensated multiplier clears signed zero. */
static inline __attribute__((always_inline)) uint32_t waveguide_unit_word(
    struct fmpm_dsp *v, const uint32_t bank, uint32_t cursor, uint32_t period)
{
    dsp_real selected = waveguide_interpolate(v, bank, cursor, period);
    uint32_t magnitude = (uint32_t)(selected >> 32) & UINT32_C(0x7fffffff);
    if (magnitude == 0 && ((uint32_t)selected << 1) == 0)
        return 0;
    if (magnitude - UINT32_C(0x1f800000) >= UINT32_C(0x40000000) || !finite_float(ds_lo(selected)))
        return WAVEGUIDE_FALLBACK;
    return (uint32_t)fp_bits(v, selected, 4);
}

/* Preview bounds already cover the unused tap. The tone core checks
 * its ring invariants before consuming the returned word. */
static FMPM_DSP_RAM_CODE __attribute__((noinline)) uint32_t waveguide_endpoint_preview(
    struct fmpm_dsp *v, enum waveguide_path path, uint32_t cursor)
{
    bool a = dsp_state(v, STATE_PERIOD_COMPLEMENT_WEIGHT) != 0;
    uint32_t period = waveguide_period(v, path, !a);
    return waveguide_unit_word(v, taps[path].bank, cursor + taps[path].advance, period);
}

static FMPM_DSP_RAM_CODE __attribute__((noinline)) uint32_t waveguide_live_endpoint(
    struct fmpm_dsp *v, enum waveguide_path path, uint32_t cursor, bool lane_a)
{
    const uint32_t unused = waveguide_period(v, path, lane_a);
    if (unused > UINT32_C(0x3f800000))
        return WAVEGUIDE_FALLBACK;
    const uint32_t period = waveguide_period(v, path, !lane_a);
    return waveguide_unit_word(v, taps[path].bank, cursor + taps[path].advance, period);
}
#endif

static FMPM_DSP_RAM_CODE dsp_real waveguide_single_bits(struct fmpm_dsp *v, enum waveguide_path path, uint32_t bits)
{
    uint32_t cursor = (uint32_t)dsp_stateBits(v, STATE_SAMPLE_CURSOR) + taps[path].advance;
    return waveguide_interpolate(v, taps[path].bank, cursor, bits);
}

static FMPM_DSP_RAM_CODE dsp_real waveguide_single(struct fmpm_dsp *v, enum waveguide_path path)
{
    return waveguide_single_bits(v, path, waveguide_period(v, path, true));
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

/* All callers pass one of the fixed banks and a wrapped ring offset.
 * The same compile-time bounds as the tap reads cover these writes. */
static DSP_INLINE void waveguide_write(struct fmpm_dsp *v, uint32_t bank, uint32_t offset, uint32_t bits)
{
#if FMPM_TONE_OPTIMISATIONS
    if ((bits & UINT32_C(0x7fffffff)) >= UINT32_C(0x5f800000))
        v->bounded_waveguides = false;
#endif
    const uint32_t address = bank + (offset & ((WAVEGUIDE_SAMPLES - 1u) * 4));
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    void *word = v->memory + (address - (0xc0000000u + FMPM_DSP_START));
    __builtin_memcpy(__builtin_assume_aligned(word, sizeof(bits)), &bits, sizeof(bits));
#else
    dsp_store(v, address, bits, 4);
#endif
}

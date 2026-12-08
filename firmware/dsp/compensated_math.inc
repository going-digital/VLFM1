/* Live values use a binary32 approximation and a binary32 residual.
 * State committed to Yamaha DSP memory retains its original word format.
 * Compile with floating-point contraction and reassociation disabled. */
#include "noise_math.inc"

static inline dsp_real ds(float hi, float lo)
{
    return (uint64_t)float_bits(hi) << 32 | float_bits(lo);
}
static inline float ds_hi(dsp_real v) { return float_from_bits((uint32_t)(v >> 32)); }
static inline float ds_lo(dsp_real v) { return float_from_bits((uint32_t)v); }

static inline dsp_real ds_renormalize(float value, float tail)
{
    float hi = value + tail;
    float lo = tail - (hi - value);
    return ds(hi, lo);
}

static FMPM_DSP_RAM_CODE dsp_real fp_add(struct fmpm_dsp *v, dsp_real a, dsp_real b)
{
    (void)v;
    float first = ds_hi(a);
    float second = ds_hi(b);
    float sum = first + second;
    // TwoSum recovers the rounding error of the first addition.
    float moved = sum - first;
    float error = (first - (sum - moved)) + (second - moved);
    return ds_renormalize(sum, error + (ds_lo(a) + ds_lo(b)));
}
static inline dsp_real fp_sub(struct fmpm_dsp *v, dsp_real a, dsp_real b)
{
    return fp_add(v, a, b ^ UINT64_C(0x8000000080000000));
}

static FMPM_DSP_RAM_CODE
#if FMPM_TONE_OPTIMISATIONS
__attribute__((always_inline)) inline
#endif
dsp_real fp_mul(struct fmpm_dsp *v, dsp_real a, dsp_real b)
{
    (void)v;
    float first = ds_hi(a);
    float second = ds_hi(b);
#if FMPM_TONE_OPTIMISATIONS
    /* Zero multiplication has zero residual for finite inputs. */
    if (((uint32_t)(a >> 32) | (uint32_t)a) << 1 == 0 &&
        finite_float(second) && finite_float(ds_lo(b)))
        return 0;
    if (((uint32_t)(b >> 32) | (uint32_t)b) << 1 == 0 &&
        finite_float(first) && finite_float(ds_lo(a)))
        return 0;
#endif
    // Split each significand into 12-bit pieces to recover the product error.
    float first_hi = float_from_bits(float_bits(first) & UINT32_C(0xfffff000));
    float second_hi = float_from_bits(float_bits(second) & UINT32_C(0xfffff000));
    float first_lo = first - first_hi;
    float second_lo = second - second_hi;
    float product = first * second;
    float error = ((first_hi * second_hi - product) + first_hi * second_lo +
                   first_lo * second_hi) + first_lo * second_lo;
    return ds_renormalize(product, error + (first * ds_lo(b) + second * ds_lo(a)));
}

static FMPM_DSP_RAM_CODE dsp_real compensated_from_wide_bits(uint64_t bits)
{
    uint32_t sign = (uint32_t)(bits >> 32) & UINT32_C(0x80000000);
    int exponent = (int)noise_exponent(bits) - 896;
    if (exponent <= 52 || exponent >= 255)
        return ds(float_from_bits(noise_narrow(bits)), 0.0f);
    float hi = float_from_bits(sign | (uint32_t)exponent << 23 |
                               (uint32_t)((bits >> 29) & UINT64_C(0x7fffff)));
    uint32_t fraction = (uint32_t)bits & UINT32_C(0x1fffffff);
#if FMPM_TONE_OPTIMISATIONS
    if (fraction == 0)
        return ds(hi, float_from_bits(sign));
#endif
    float scale = float_from_bits(sign | (uint32_t)(exponent - 52) << 23);
    return ds_renormalize(hi, (float)fraction * scale);
}

static inline dsp_real fp_from_bits(struct fmpm_dsp *v, uint64_t bits, unsigned bytes)
{
    (void)v;
    return bytes == 4 ? (uint64_t)(uint32_t)bits << 32 : compensated_from_wide_bits(bits);
}

static inline dsp_real fp_from_int(int32_t value)
{
    return ds((float)value, 0.0f);
}

static inline float fp_out(dsp_real value) { return ds_hi(value); }

static FMPM_DSP_RAM_CODE uint64_t fp_bits(struct fmpm_dsp *v, dsp_real value, unsigned bytes)
{
    (void)v;
    uint32_t hi = (uint32_t)(value >> 32);
    if (bytes == 8)
        return noise_add(noise_widen(hi), noise_widen((uint32_t)value));
    // The Yamaha word store rounds toward negative infinity.
    if (ds_lo(value) < 0.0f)
        return (hi << 1) == 0 ? UINT32_C(0x80000001) :
               hi + (hi & UINT32_C(0x80000000) ? 1u : UINT32_MAX);
    return hi;
}

static FMPM_DSP_RAM_CODE uint32_t fp_integer(struct fmpm_dsp *v, dsp_real value, unsigned bytes)
{
    (void)v;
    (void)bytes;
    float hi = ds_hi(value);
    if (!(hi >= -0x1p31f && hi < 0x1p31f))
        return UINT32_C(0x80000000);
#if defined(FMPM_FM1) && !defined(PLAT_HOST)
    int32_t whole;
    __asm__("%0 = ftoi(%1) (floor)" : "=r"(whole) : "r"(hi));
    return (uint32_t)whole - ((float)whole == hi && ds_lo(value) < 0.0f);
#else
    int32_t whole = (int32_t)hi;
    float converted = (float)whole;
    return (uint32_t)whole - (converted > hi || (converted == hi && ds_lo(value) < 0.0f));
#endif
}

#if FMPM_TONE_OPTIMISATIONS
/* The source words share their sign and exponent. Interpolate in
 * their common significand unit and recover both compensated words. */
static FMPM_DSP_RAM_CODE __attribute__((noinline)) dsp_real fp_mix_fraction_words(
    uint32_t to, uint32_t from, uint32_t numerator, unsigned shift)
{
    int32_t difference = signed32(to - from);
    uint64_t product;
#if defined(FMPM_FM1) && !defined(PLAT_HOST)
    __asm__("%0 = %1 * %2 (s)" : "=&r"(product) : "r"(difference), "r"(numerator));
#else
    product = (uint64_t)((int64_t)difference * (int32_t)numerator);
#endif
    uint32_t unit = UINT32_C(1) << shift;
    uint32_t remainder = (uint32_t)product & (unit - 1u);
    /* At these shifts, taking the low word gives the same signed floor
     * for a negative product as an arithmetic right shift. */
    uint32_t floor = from + (uint32_t)(product >> shift);
    uint32_t up = (remainder + unit / 2u - 1u + (floor & 1u)) >> shift;
    float high = float_from_bits(floor + up);
    int32_t residual = (int32_t)remainder - (up ? (int32_t)unit : 0);
    uint32_t exponent = from & UINT32_C(0x7f800000);
    uint32_t sign = from & UINT32_C(0x80000000);
    float scale = float_from_bits(sign | (exponent - ((23u + shift) << 23)));
    return ds(high, (float)residual * scale + 0.0f);
}
#endif

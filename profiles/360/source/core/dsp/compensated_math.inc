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

static FMPM_DSP_RAM_CODE
#if defined(FMPM_FM1) && defined(FMPM_RENDER_PIPELINE) && FMPM_TONE_OPTIMISATIONS
__attribute__((always_inline)) inline
#endif
dsp_real fp_add(struct fmpm_dsp *v, dsp_real a, dsp_real b)
{
    (void)v;
    float first = ds_hi(a);
    float second = ds_hi(b);
    float sum = first + second;
    // TwoSum recovers the rounding error of the first addition.
    float moved = sum - first;
    float error = (first - (sum - moved)) + (second - moved);
#if FMPM_NOISE_WORKER
    if (__builtin_constant_p((uint32_t)a) && __builtin_constant_p((uint32_t)b) &&
        (uint32_t)(a | b) == 0 && finite_float(sum))
        return ds(sum + 0.0f, error + 0.0f);
#endif
    return ds_renormalize(sum, error + (ds_lo(a) + ds_lo(b)));
}
static inline dsp_real fp_sub(struct fmpm_dsp *v, dsp_real a, dsp_real b)
{
    return fp_add(v, a, b ^ UINT64_C(0x8000000080000000));
}

/* Pi32v2 rounds the multiply and add separately, like the C fallback.
 * A fused operation here would change the compensation error. */
static inline __attribute__((always_inline)) float ds_add_product(float acc, float a, float b)
{
#if defined(FMPM_FM1) && !defined(PLAT_HOST)
    __asm__ ("%0 += %1 * %2 (f)" : "+r"(acc) : "r"(a), "r"(b));
    return acc;
#else
    return acc + a * b;
#endif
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
    float error = first_hi * second_hi - product;
    error = ds_add_product(error, first_hi, second_lo);
    error = ds_add_product(error, first_lo, second_hi);
    error = ds_add_product(error, first_lo, second_lo);
#if FMPM_NOISE_WORKER
    if (__builtin_constant_p((uint32_t)a) && __builtin_constant_p((uint32_t)b) &&
        (uint32_t)(a | b) == 0 &&
        ((float_bits(product) & 0x7fffffffu) - 0x20000000u < 0x40000000u))
        return ds(product, error + 0.0f);
#endif
    float cross = ds_add_product(first * ds_lo(b), second, ds_lo(a));
    return ds_renormalize(product, error + cross);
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
    __asm__ ("%0 = ftoi(%1) (floor)" : "=r"(whole) : "r"(hi));
    return (uint32_t)whole - ((float)whole == hi && ds_lo(value) < 0.0f);
#else
    int32_t whole = (int32_t)hi;
    float converted = (float)whole;
    return (uint32_t)whole - (converted > hi || (converted == hi && ds_lo(value) < 0.0f));
#endif
}

/* The input and previous sample share a finite, normal exponent and sign.
 * Take the two Q15 partial products before reconstructing the exact tail. */
static FMPM_DSP_RAM_CODE __attribute__((noinline)) dsp_real fp_mix_q15(
    uint32_t input, uint32_t previous, uint32_t q15)
{
    uint32_t exponent = previous & UINT32_C(0x7f800000);
                uint32_t delta = input - previous;
                uint32_t lower = delta & UINT32_C(0x7fff);
                int32_t upper = (int32_t)(delta >> 15) - (delta >> 31 ? 131072 : 0);
                int32_t upper_product;
                uint32_t lower_product;
    #if defined(FMPM_FM1) && !defined(PLAT_HOST)
                uint32_t halves = lower | (uint32_t)(uint16_t)upper << 16;
                uint64_t products;
                __asm__("%0 = %1.h,%1.l *|* %2.l,%2.l (ssat)"
                        : "=&r"(products) : "r"(halves), "r"(q15));
                lower_product = (uint32_t)products;
                upper_product = signed32((uint32_t)(products >> 32));
    #else
                lower_product = lower * q15;
                upper_product = upper * (int32_t)q15;
    #endif
                uint32_t base = previous + (uint32_t)upper_product + (lower_product >> 15);
                uint32_t remaining = lower_product & UINT32_C(0x7fff);
                bool round_up = remaining > UINT32_C(0x4000) ||
                                (remaining == UINT32_C(0x4000) && (base & 1u));
                float rounded = float_from_bits(base + round_up);
                uint32_t scale_word = (exponent - (38u << 23)) | (previous & UINT32_C(0x80000000));
                int32_t residual = (int32_t)remaining - (round_up ? 32768 : 0);
                return ds(rounded, (float)residual * float_from_bits(scale_word) + 0.0f);
}

/* The two source words have the same finite exponent and sign. In their
 * common significand unit the full fractional tap fits in a 46-bit
 * integer product. Recover both compensated words after ties-to-even. */
static FMPM_DSP_RAM_CODE __attribute__((noinline)) dsp_real fp_mix_fraction_words(
    uint32_t to, uint32_t from, uint32_t numerator, unsigned shift)
{
    /* These words share their sign and exponent, so the difference
     * fits in a signed 24-bit integer. The low word of the shifted
     * product is the signed floor even when using an unsigned shift. */
    int32_t difference = signed32(to - from);
    uint64_t product;
#if defined(FMPM_FM1) && !defined(PLAT_HOST)
    __asm__("%0 = %1 * %2 (s)" : "=&r"(product) : "r"(difference), "r"(numerator));
#else
    product = (uint64_t)((int64_t)difference * (int32_t)numerator);
#endif
    uint32_t unit = UINT32_C(1) << shift;
    uint32_t remainder = (uint32_t)product & (unit - 1u);
    uint32_t floor = from + (uint32_t)(product >> shift);
    uint32_t up = (remainder + unit / 2u - 1u + (floor & 1u)) >> shift;
    float high = float_from_bits(floor + up);
    int32_t residual = (int32_t)remainder - (up ? (int32_t)unit : 0);
    uint32_t exponent = from & UINT32_C(0x7f800000);
    uint32_t sign = from & UINT32_C(0x80000000);
    float scale = float_from_bits(sign | (exponent - ((23u + shift) << 23)));
    return ds(high, (float)residual * scale + 0.0f);
}

/* One-pole updates within a common exponent can use the same binary32
 * significand unit for both samples. A Q15 coefficient lets the two signed
 * 16-bit products retain the complete 39-bit result before reconstruction. */
static inline __attribute__((always_inline)) dsp_real fp_lowpass_word(
    struct fmpm_dsp *v, uint32_t input, uint32_t previous, uint32_t coefficient)
{
    uint32_t exponent = previous & UINT32_C(0x7f800000);
    if (((input ^ previous) >> 23) == 0 &&
        exponent - UINT32_C(0x20000000) < UINT32_C(0x40000000) &&
        coefficient - UINT32_C(0x38000000) < UINT32_C(0x07800000)) {
        unsigned shift = 135u - (coefficient >> 23);
        uint32_t significand = UINT32_C(0x00800000) | (coefficient & UINT32_C(0x007fffff));
        uint32_t q15 = significand >> shift;
        if ((q15 << shift) == significand) {
            return fp_mix_q15(input, previous, q15);
        }
    }
    dsp_real initial = fp_from_bits(v, previous, 4);
    dsp_real difference = fp_sub(v, fp_from_bits(v, input, 4), initial);
    return fp_add(v, fp_mul(v, difference, fp_from_bits(v, coefficient, 4)), initial);
}

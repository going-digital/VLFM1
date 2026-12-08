/* The noise oscillator retains its binary64 state. Its inputs are normal
 * binary32 coefficients and exact power-of-two scales from the image.
 * Work on the significands so this loop can run without software libm. */
#define NOISE_SIGN UINT64_C(0x8000000000000000)
#define NOISE_FRACTION UINT64_C(0x000fffffffffffff)
#define NOISE_IMPLICIT (UINT64_C(1) << 52)

static inline unsigned noise_exponent(uint64_t value)
{
    return (unsigned)(value >> 52) & 2047u;
}

static inline unsigned noise_top(uint64_t nonzero)
{
    uint32_t high = (uint32_t)(nonzero >> 32);
    return high ? 63u - (unsigned)__builtin_clz(high) : 31u - (unsigned)__builtin_clz((uint32_t)nonzero);
}

static inline uint64_t noise_word(uint64_t sign, unsigned exponent, uint64_t significand)
{
    return sign | ((uint64_t)exponent << 52) | (significand & NOISE_FRACTION);
}

static inline uint64_t noise_widen(uint32_t value)
{
    uint64_t sign = (uint64_t)(value & UINT32_C(0x80000000)) << 32;
    unsigned exponent = (value >> 23) & 255;
    uint32_t fraction = value & UINT32_C(0x7fffff);
    if (exponent != 0)
        return noise_word(sign, exponent + 896, (uint64_t)fraction << 29);
    if (fraction == 0)
        return sign;
    unsigned top = 31u - (unsigned)__builtin_clz(fraction);
    return noise_word(sign, top + 874, (uint64_t)fraction << (52u - top));
}

static inline uint64_t noise_shift_jam(uint64_t value, unsigned distance)
{
    if (distance == 0)
        return value;
    if (distance >= 64)
        return value != 0;
    return (value >> distance) | ((value << (64 - distance)) != 0);
}

static inline uint64_t noise_round_down(uint64_t sign, unsigned exponent, uint64_t significand, bool more)
{
    significand += sign && more;
    if (significand == (NOISE_IMPLICIT << 1)) {
        significand >>= 1;
        ++exponent;
    }
    return noise_word(sign, exponent, significand);
}

static FMPM_DSP_RAM_CODE uint64_t noise_add(uint64_t a, uint64_t b)
{
    if ((a & ~NOISE_SIGN) < (b & ~NOISE_SIGN)) {
        uint64_t temp = a;
        a = b;
        b = temp;
    }
    unsigned a_exponent = noise_exponent(a), b_exponent = noise_exponent(b);
    if (b_exponent == 0)
        return (a & ~NOISE_SIGN) != 0 ? a : a | b;
    uint64_t left = ((a & NOISE_FRACTION) | NOISE_IMPLICIT) << 3;
    uint64_t right = noise_shift_jam(((b & NOISE_FRACTION) | NOISE_IMPLICIT) << 3, a_exponent - b_exponent);
    uint64_t combined = ((a ^ b) & NOISE_SIGN) != 0 ? left - right : left + right;
    if (combined == 0)
        return NOISE_SIGN;
    unsigned top = noise_top(combined);
    if (top > 55)
        combined = noise_shift_jam(combined, top - 55);
    else
        combined <<= 55 - top;
    return noise_round_down(a & NOISE_SIGN, a_exponent + top - 55, combined >> 3, (combined & 7) != 0);
}

#if defined(FMPM_FM1) && !defined(PLAT_HOST)
__attribute__((noinline))
#endif
static FMPM_DSP_RAM_CODE uint64_t noise_product_words(uint32_t left, uint32_t right)
{
    return (uint64_t)left * right;
}

static FMPM_DSP_RAM_CODE uint64_t noise_multiply(uint64_t a, uint32_t b)
{
    uint64_t sign = (a ^ ((uint64_t)b << 32)) & NOISE_SIGN;
    unsigned a_exponent = noise_exponent(a);
    unsigned b_exponent = (b >> 23) & 255;
    uint32_t right = b & UINT32_C(0x7fffff);
    if (a_exponent == 0 || (b_exponent == 0 && right == 0))
        return sign;
#if FMPM_NOISE_WORKER
    unsigned scaled_exponent = a_exponent + b_exponent - 127u;
    if (right == 0 && scaled_exponent - 1u < 2046u)
        return noise_word(sign, scaled_exponent, a);
#endif
    int float_exponent = (int)b_exponent;
    if (b_exponent == 0) {
        unsigned top = 31u - (unsigned)__builtin_clz(right);
        right <<= 23 - top;
        float_exponent = (int)top - 22;
    }
    right |= UINT32_C(0x800000);
    uint64_t left = (a & NOISE_FRACTION) | NOISE_IMPLICIT;
    uint64_t low = noise_product_words((uint32_t)left, right);
    uint64_t high = noise_product_words((uint32_t)(left >> 32), right);
    uint64_t combined = low + (high << 32);
    unsigned carry = (unsigned)(high >> 32) + (combined < low);
    unsigned shift = carry >= 4096 ? 24u : 23u;
    uint64_t significand = (combined >> shift) | ((uint64_t)carry << (64 - shift));
    return noise_round_down(sign, (unsigned)((int)a_exponent + float_exponent - 127) + shift - 23u,
                            significand, ((uint32_t)combined & ((1u << shift) - 1)) != 0);
}

static FMPM_DSP_RAM_CODE uint32_t noise_narrow(uint64_t value)
{
    uint32_t sign = (uint32_t)(value >> 32) & UINT32_C(0x80000000);
    int exponent = (int)noise_exponent(value) - 896;
    if (exponent < -23)
        return sign;
    if (exponent >= 255)
        return sign | UINT32_C(0x7f800000);
    unsigned shift = exponent <= 0 ? (unsigned)(30 - exponent) : 29;
    uint64_t raw = (value & NOISE_FRACTION) | NOISE_IMPLICIT;
    uint32_t rounded = (uint32_t)(raw >> shift);
    uint64_t half = UINT64_C(1) << (shift - 1);
    rounded += (raw & ((half << 1) - 1)) > half || ((raw & ((half << 1) - 1)) == half && (rounded & 1));
    if (exponent <= 0)
        return sign | rounded;
    return sign | ((((unsigned)exponent - 1) << 23) + rounded);
}

/* Scale the affine result by 16 and wrap around the odd integers. The
 * subtraction that performs the wrap is exact by Sterbenz's lemma. */
static FMPM_DSP_RAM_CODE uint64_t noise_wrap(uint64_t affine)
{
    unsigned exponent = noise_exponent(affine);
    if (exponent == 0)
        return NOISE_SIGN;
    uint64_t sign = affine & NOISE_SIGN;
    exponent += 4;
    if (exponent < 1023)
        return noise_word(sign, exponent, affine);
    unsigned fixed = 1075 - exponent;
    uint64_t mantissa = (affine & NOISE_FRACTION) | NOISE_IMPLICIT;
    unsigned whole = (unsigned)(mantissa >> fixed);
    bool fractional = (mantissa << (64 - fixed)) != 0;
    unsigned correction = (whole + (sign ? fractional : 1)) & ~1u;
    uint64_t correction_word = (uint64_t)correction << fixed;
    if (correction_word > mantissa) {
        mantissa = correction_word - mantissa;
        sign ^= NOISE_SIGN;
    } else {
        mantissa -= correction_word;
    }
    if (mantissa == 0)
        return NOISE_SIGN;
    unsigned normalize = 52u - noise_top(mantissa);
    return noise_word(sign, exponent - normalize, mantissa << normalize);
}

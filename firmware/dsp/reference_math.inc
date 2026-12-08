/* Arithmetic used to match the recovered Yamaha DSP sample by sample. */
static uint64_t double_bits(double value)
{
    return ((union { double value; uint64_t bits; }){.value = value}).bits;
}

static double double_from_bits(uint64_t bits)
{
    return ((union { double value; uint64_t bits; }){.bits = bits}).value;
}

static const uint64_t magnitude_mask = UINT64_C(0x7fffffffffffffff);
static const uint64_t sign_mask = UINT64_C(0x8000000000000000);
static const uint64_t fraction_mask = UINT64_C(0x000fffffffffffff);
static const uint64_t exponent_mask = UINT64_C(0x7ff0000000000000);

static bool supported_magnitude(uint64_t magnitude)
{
    return magnitude == 0 || (magnitude >= UINT64_C(0x0360000000000000) && magnitude < exponent_mask);
}

static uint64_t next_double_down(uint64_t bits)
{
    if ((bits & magnitude_mask) == 0)
        return sign_mask | 1;
    return bits & sign_mask ? bits + 1 : bits - 1;
}

#if defined(FMPM_FM1) && !defined(PLAT_HOST)
/* On PI32v2, isolate widening multiplies from loads in the audio path. */
__attribute__((noinline))
#endif
static uint64_t product_words(uint32_t left, uint32_t right)
{
    return (uint64_t)left * right;
}

/* Compare the exact product of the positive binary significands with the
 * rounded significand on the same scale. The exact product is up to 106 bits. */
static int compare_product(uint64_t a, uint64_t b, uint64_t rounded)
{
    unsigned a_exponent = (unsigned)(a >> 52);
    unsigned b_exponent = (unsigned)(b >> 52);
    unsigned r_exponent = (unsigned)(rounded >> 52);
    uint64_t left = (a & fraction_mask) | (a_exponent ? UINT64_C(1) << 52 : 0);
    uint64_t right = (b & fraction_mask) | (b_exponent ? UINT64_C(1) << 52 : 0);
    uint64_t result = (rounded & fraction_mask) | UINT64_C(1) << 52;
    unsigned shift = r_exponent + 1075u - (a_exponent ? a_exponent : 1u) -
                     (b_exponent ? b_exponent : 1u);
    uint64_t low = product_words((uint32_t)left, (uint32_t)right);
    uint64_t cross_ab = product_words((uint32_t)(left >> 32), (uint32_t)right);
    uint64_t cross_ba = product_words((uint32_t)(right >> 32), (uint32_t)left);
    uint64_t middle = (low >> 32) + (uint32_t)cross_ab + (uint32_t)cross_ba;
    uint64_t high = product_words((uint32_t)(left >> 32), (uint32_t)(right >> 32)) +
                    (cross_ab >> 32) + (cross_ba >> 32) + (middle >> 32);
    low = (middle << 32) | (uint32_t)low;
    uint64_t result_high = shift ? result >> (64u - shift) : 0;
    uint64_t result_low = result << shift;
    if (high != result_high)
        return high > result_high ? 1 : -1;
    return (low > result_low) - (low < result_low);
}

static double fp_add(struct fmpm_dsp *v, double a, double b)
{
    double sum = a + b;
    double tail = sum - a;
    double residual = (a - (sum - tail)) + (b - tail);
    uint64_t bits = double_bits(sum);
    if ((bits & magnitude_mask) == 0 && residual == 0.0 && (double_bits(a) | double_bits(b)) != 0)
        return -0.0;
    if (residual < 0.0)
        bits = next_double_down(bits);
    if (!supported_magnitude(bits & magnitude_mask))
        v->failed = true;
    return double_from_bits(bits);
}

static double fp_sub(struct fmpm_dsp *v, double a, double b) { return fp_add(v, a, -b); }

static double fp_mul(struct fmpm_dsp *v, double a, double b)
{
    double product = a * b;
    uint64_t bits = double_bits(product);
    uint64_t magnitude = bits & magnitude_mask;
    uint64_t left = double_bits(a) & magnitude_mask;
    uint64_t right = double_bits(b) & magnitude_mask;
    if (!supported_magnitude(magnitude) || (magnitude == 0 && left != 0 && right != 0)) {
        v->failed = true;
    } else if (magnitude != 0 && ((left | right) & UINT64_C(0x1fffffff)) != 0 &&
               (left & fraction_mask) != 0 && (right & fraction_mask) != 0) {
        int compare = compare_product(left, right, magnitude);
        if (bits & sign_mask ? compare > 0 : compare < 0)
            bits = next_double_down(bits);
        if (!supported_magnitude(bits & magnitude_mask))
            v->failed = true;
    }
    return double_from_bits(bits);
}

static double fp_from_bits(struct fmpm_dsp *v, uint64_t bits, unsigned bytes)
{
    (void)v;
    if (bytes == 4)
        return float_from_bits((uint32_t)bits);
    return double_from_bits(bits);
}

static uint64_t fp_bits(struct fmpm_dsp *v, double value, unsigned bytes)
{
    (void)v;
    if (bytes == 4) {
        float stored = (float)value;
        uint32_t bits = float_bits(stored);
        if ((double)stored > value) {
            if ((bits & UINT32_C(0x7fffffff)) == 0)
                return UINT32_C(0x80000001);
            bits = bits & UINT32_C(0x80000000) ? bits + 1 : bits - 1;
        }
        return bits;
    }
    return double_bits(value);
}

static uint64_t fp_integer(struct fmpm_dsp *v, double value, unsigned bytes)
{
    (void)v;
    double limit = bytes == 4 ? 0x1p31 : 0x1p63;
    if (!(value >= -limit && value < limit))
        return bytes == 4 ? UINT32_C(0x80000000) : UINT64_C(0x8000000000000000);
    int64_t integer = (int64_t)value;
    integer -= (double)integer > value;
    return bytes == 4 ? (uint32_t)integer : (uint64_t)integer;
}

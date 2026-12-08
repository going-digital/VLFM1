/* Single-precision arithmetic for the experimental Pi32v2 audio path. */
static inline float fp_add(struct fmpm_dsp *v, float a, float b) { (void)v; return a + b; }
static inline float fp_sub(struct fmpm_dsp *v, float a, float b) { (void)v; return a - b; }
static inline float fp_mul(struct fmpm_dsp *v, float a, float b) { (void)v; return a * b; }

static float fp_from_bits(struct fmpm_dsp *v, uint64_t bits, unsigned bytes)
{
    if (bytes == 4)
        return float_from_bits((uint32_t)bits);
    // The wide reads here are the original image's exact power-of-two constants.
    uint32_t high = (uint32_t)(bits >> 32);
    int exponent = (int)((high >> 20) & 2047);
    if (exponent == 0)
        return float_from_bits(high & UINT32_C(0x80000000));
    if (exponent < 897 || exponent > 1150 || (bits & UINT64_C(0x000fffffffffffff))) {
        v->failed = true;
        return 0.0f;
    }
    return float_from_bits((high & UINT32_C(0x80000000)) | (uint32_t)(exponent - 896) << 23);
}

static inline uint32_t fp_bits(struct fmpm_dsp *v, float value, unsigned bytes)
{
    (void)v;
    (void)bytes;
    return float_bits(value);
}

static inline uint32_t fp_integer(struct fmpm_dsp *v, float value, unsigned bytes)
{
    (void)v;
    (void)bytes;
    if (!(value >= -0x1p31f && value < 0x1p31f))
        return UINT32_C(0x80000000);
    int32_t integer = (int32_t)value;
    return (uint32_t)(integer - ((float)integer > value));
}

#ifdef FMPM_PRESSURE_TABLE
#include "generated_pressure.inc"

#if FMPM_RENDER_PIPELINE && defined(FM1B_CACHE_RAM) && FM1B_CACHE_RAM >= 7
/* This copy is read by the tone core only. Retain flash lookup if the board
 * does not pass the platform's data-cache RAM test. */
static const int16_t *pressure_ram;
void fmpm_dsp_pressure_ram(void *memory, unsigned bytes)
{
    if (memory && bytes >= 28 * 1024) {
        memcpy(memory, pressure_table + 0x0800, (PRESSURE_TAIL_FIRST - 0x0800u) * sizeof(int16_t));
        pressure_ram = memory;
    }
}
#endif

#else
#include "pressure_words.inc"
#endif

enum { PRESSURE_RESIDUAL = 0x0800, PRESSURE_FRESH_SHAPE = 0x1801, PRESSURE_PARENT_PRESSURE = 0x2801 };

static FMPM_DSP_RAM_CODE uint32_t pressure_index(uint32_t region, uint32_t offset) { return region + offset; }

#ifdef FMPM_PRESSURE_TABLE
static FMPM_DSP_RAM_CODE __attribute__((noinline)) int16_t pressure_tail_word(struct fmpm_dsp *v, uint32_t address)
{
    if (address >= 0x4000u) {
        if (address != 0x4000u)
            v->failed = true;
        return 0;
    }
    unsigned offset = address - PRESSURE_TAIL_FIRST;
    const struct pressure_tail_block *block = &pressure_tail[offset >> 4];
    unsigned index = offset & 15u;
    unsigned correction = (block->corrections[index >> 1] >> ((index & 1u) * 4u)) & 15u;
    return (int16_t)(block->base + ((int32_t)block->step * (int32_t)index) / 16 + (int32_t)correction - 1);
}
#endif

static FMPM_DSP_RAM_CODE int16_t pressure_q15(struct fmpm_dsp *v, uint32_t address)
{
#ifdef FMPM_PRESSURE_TABLE
    if (address >= PRESSURE_TAIL_FIRST)
        return pressure_tail_word(v, address);
#else
    if (address >= 0x4000u) {
        if (address != 0x4000u)
            v->failed = true;
        return 0;
    }
#endif
#ifdef FMPM_PRESSURE_TABLE
#if FMPM_RENDER_PIPELINE && defined(FM1B_CACHE_RAM) && FM1B_CACHE_RAM >= 7
    int16_t word = pressure_ram && address >= 0x0800 ? pressure_ram[address - 0x0800] : pressure_table[address];
#else
    int16_t word = pressure_table[address];
#endif
#else
    int16_t word = pressure_word(address);
#endif
    return word;
}

static inline dsp_real pressure_from_q15(struct fmpm_dsp *v, int32_t word)
{
    return fp_from_bits(v, float_bits((float)word * 0x1p-15f), 4);
}

static inline uint32_t pressure_bits(struct fmpm_dsp *v, uint32_t address)
{
    return float_bits((float)pressure_q15(v, address) * 0x1p-15f);
}

static FMPM_DSP_RAM_CODE dsp_real pressure_value(struct fmpm_dsp *v, uint32_t address)
{
    return fp_from_bits(v, pressure_bits(v, address), 4);
}

#ifdef FMPM_COMPENSATED_DSP
/* The table words already use Q15. Keep the original precision by using
 * the packed path only when the interpolation weight also fits Q15 exactly. */
static inline __attribute__((always_inline)) dsp_real pressure_scale_short(
    struct fmpm_dsp *v, dsp_real fraction, int32_t delta, dsp_real slope)
{
    const uint32_t high = (uint32_t)(fraction >> 32);
    if ((high & UINT32_C(0x7fffffff)) - UINT32_C(0x20000000) < UINT32_C(0x1f800000) &&
        (uint32_t)(delta + 4095) <= 8190u) {
        if (!delta)
            return 0;
        /* This Q15 slope has at most 12 significant bits. The lower
         * piece of the multiplicand is zero in the existing product. */
        const float first = ds_hi(fraction);
        const float coarse = float_from_bits(high & UINT32_C(0xfffff000));
        const float second = ds_hi(slope);
        const float product = first * second;
        const float error = ds_add_product(coarse * second - product, first - coarse, second);
        const float residual = second * ds_lo(fraction) + 0.0f;
        return ds_renormalize(product, error + residual);
    }
    return fp_mul(v, fraction, slope);
}

static inline bool pressure_fixed_blend(int16_t low, int16_t high, dsp_real fraction, dsp_real *out)
{
    if ((uint32_t)fraction != 0)
        return false;
    uint32_t weight_word = (uint32_t)(fraction >> 32);
    if (weight_word - UINT32_C(0x38000000) >= UINT32_C(0x07800000))
        return false;
    float scaled = ds_hi(fraction) * 32768.0f;
    int32_t weight = (int32_t)scaled;
    if ((float)weight != scaled)
        return false;

    int32_t total;
#if defined(FMPM_FM1) && !defined(PLAT_HOST)
    uint32_t samples = (uint16_t)low | (uint32_t)(uint16_t)high << 16;
    uint32_t weights = (uint32_t)(32768 - weight) | (uint32_t)weight << 16;
    uint64_t products;
    __asm__("%0 = %1.h,%1.l *|* %2.h,%2.l (ssat)"
            : "=&r"(products) : "r"(samples), "r"(weights));
    total = signed32((uint32_t)products) + signed32((uint32_t)(products >> 32));
#else
    total = low * (32768 - weight) + high * weight;
#endif
    float rounded = (float)total;
    *out = ds(rounded * 0x1p-30f, (float)(total - (int32_t)rounded) * 0x1p-30f);
    return true;
}
#endif

static FMPM_DSP_RAM_CODE struct pressure_result pressure_residual_shape(struct fmpm_dsp *v, uint32_t residual, dsp_real fraction,
                                                      uint32_t shape)
{
    int32_t low = pressure_q15(v, residual);
    int32_t high = pressure_q15(v, residual + 1);
    /* The table values and their difference are exact in Q15. Convert the
     * difference once, at the compensated interpolation boundary. */
    dsp_real base = pressure_from_q15(v, low);
    dsp_real slope = pressure_from_q15(v, high - low);
#ifdef FMPM_COMPENSATED_DSP
    dsp_real interpolated = base;
    if (fraction != 0 && !(low == high && finite_float(ds_hi(fraction)) && finite_float(ds_lo(fraction))) &&
        !pressure_fixed_blend((int16_t)low, (int16_t)high, fraction, &interpolated))
        interpolated = fp_add(v, pressure_scale_short(v, fraction, high - low, slope), base);
#else
    dsp_real interpolated = fp_add(v, fp_mul(v, fraction, slope), base);
#endif
    uint32_t bits = pressure_bits(v, PRESSURE_FRESH_SHAPE + shape);
    return (struct pressure_result){interpolated, fp_from_bits(v, bits, 4), bits};
}

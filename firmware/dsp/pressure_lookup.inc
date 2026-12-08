#ifdef FMPM_PRESSURE_TABLE
#include "generated_pressure.inc"

#ifdef FMPM_RENDER_PIPELINE
/* This copy is read by the tone core only. Retain flash lookup if the board
 * does not pass the platform's data-cache RAM test. */
static const int16_t *pressure_ram;
void fmpm_dsp_pressure_ram(void *memory, unsigned bytes)
{
    if (memory && bytes >= 28 * 1024) {
        memcpy(memory, pressure_table + 0x0800, 28 * 1024);
        pressure_ram = memory;
    }
}
#endif

#else
#include "pressure_words.inc"
#endif

enum { PRESSURE_RESIDUAL = 0x0800, PRESSURE_FRESH_SHAPE = 0x1801, PRESSURE_PARENT_PRESSURE = 0x2801 };

static FMPM_DSP_RAM_CODE uint32_t pressure_index(uint32_t region, uint32_t offset) { return region + offset; }

static FMPM_DSP_RAM_CODE uint32_t pressure_bits(struct fmpm_dsp *v, uint32_t address)
{
    if (address >= 0x4000u) {
        if (address != 0x4000u)
            v->failed = true;
        return 0;
    }
#ifdef FMPM_PRESSURE_TABLE
#ifdef FMPM_RENDER_PIPELINE
    int16_t word = pressure_ram && address >= 0x0800 ? pressure_ram[address - 0x0800] : pressure_table[address];
#else
    int16_t word = pressure_table[address];
#endif
#else
    int16_t word = pressure_word(address);
#endif
    return float_bits((float)word / 32768.0f);
}

static FMPM_DSP_RAM_CODE dsp_real pressure_value(struct fmpm_dsp *v, uint32_t address)
{
    return fp_from_bits(v, pressure_bits(v, address), 4);
}

static FMPM_DSP_RAM_CODE struct pressure_result pressure_residual_shape(struct fmpm_dsp *v, uint32_t residual, dsp_real fraction,
                                                      uint32_t shape)
{
    dsp_real base = pressure_value(v, residual);
    dsp_real next = pressure_value(v, residual + 1);
#ifdef FMPM_COMPENSATED_DSP
    dsp_real interpolated = fraction == 0 ? base :
        fp_add(v, fp_mul(v, fraction, fp_sub(v, next, base)), base);
#else
    dsp_real interpolated = fp_add(v, fp_mul(v, fraction, fp_sub(v, next, base)), base);
#endif
    uint32_t bits = pressure_bits(v, PRESSURE_FRESH_SHAPE + shape);
    return (struct pressure_result){interpolated, fp_from_bits(v, bits, 4), bits};
}

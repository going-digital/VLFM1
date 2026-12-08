/* This profile fills its lookup from an independently compiled evaluator
 * when the browser builds the image. The linked template has no values. */
extern const int16_t rom_pressure[0x4000];

#if FMPM_RENDER_PIPELINE && defined(FM1B_CACHE_RAM) && FM1B_CACHE_RAM >= 7
static const int16_t *pressure_ram;
void fmpm_dsp_pressure_ram(void *memory, unsigned bytes)
{
    size_t length = (0x4000u - 0x0800u) * sizeof(rom_pressure[0]);
    if (memory && bytes >= length) {
        memcpy(memory, rom_pressure + 0x0800, length);
        pressure_ram = memory;
    }
}
#endif

enum { PRESSURE_RESIDUAL = 0x0800, PRESSURE_FRESH_SHAPE = 0x1801, PRESSURE_PARENT_PRESSURE = 0x2801 };

static FMPM_DSP_RAM_CODE uint32_t pressure_index(uint32_t region, uint32_t offset) { return region + offset; }

static FMPM_DSP_RAM_CODE int16_t pressure_q15(struct fmpm_dsp *v, uint32_t address)
{
    if (address >= 0x4000u) {
        if (address != 0x4000u)
            v->failed = true;
        return 0;
    }
#if FMPM_RENDER_PIPELINE && defined(FM1B_CACHE_RAM) && FM1B_CACHE_RAM >= 7
    if (pressure_ram && address >= 0x0800u)
        return pressure_ram[address - 0x0800u];
#endif
    return rom_pressure[address];
}

static const uint8_t coefficient_map[3][256] = {
#include "coefficient_map.inc"
};

int fmpm_coefficient_parameter(unsigned mode, uint8_t slot)
{
    if (mode > 2 || coefficient_map[mode][slot] == UINT8_MAX)
        return -1;
    return coefficient_map[mode][slot];
}

static int32_t signed_coefficient(uint16_t word)
{
    return word <= INT16_MAX ? word : (int32_t)word - 65536;
}

static void initialize_word(struct fmpm_dsp *voice, uint8_t slot, uint16_t word)
{
    int index = fmpm_coefficient_parameter(voice->mode, slot);
    if (index >= 0) {
        float value = (float)signed_coefficient(word) / 32768.0f;
        fmpm_dsp_parameter(voice, (unsigned)index, value, false);
        fmpm_dsp_parameter(voice, (unsigned)index, value, true);
    }
}

int fmpm_coefficients_init(struct fmpm_dsp *voice, const struct fmpm_coefficient_tables *tables, bool new_image)
{
    static const uint8_t output_slots[3][2] = {{0xf3, 0xfb}, {0xe5, 0xed}, {0xe5, 0xe7}};
    static const uint8_t mute_slots[3][16] = {
        {0xa8, 0x8c, 0xa6, 0xa8, 0x87, 0x57, 0x59, 0x75, 0x7a, 0x7b, 0x7f, 0x7e, 0x4d, 0x4e, 0x3b, 0x27},
        {0xa7, 0x8f, 0xa5, 0xa7, 0x8a, 0x5a, 0x5c, 0x78, 0x7b, 0x7c, 0x82, 0x7f, 0x4d, 0x4c, 0x3b, 0x27},
        {0xa7, 0x8f, 0xa5, 0xa7, 0x8a, 0x5a, 0x5c, 0x78, 0x7b, 0x7c, 0x82, 0x7f, 0x4c, 0x4d, 0x3b, 0x27},
    };
    static const uint8_t fixed_slots[2][7] = {
        {0xb5, 0xb0, 0x42, 0x50, 0x4f, 0xf2, 0xf1},
        {0xb2, 0xad, 0x41, 0x4f, 0x4e, 0xe4, 0xe3},
    };
    static const uint16_t fixed_values[] = {0x4000, 0x4000, 0x4000, 0x7fff, 0x7fff, 0, 0x7fff};
    unsigned mode = voice->mode;
    if (mode > 2)
        return -1;
    if (new_image) {
        for (unsigned i = 0; i < 256; ++i) {
            const uint8_t *word = tables->image[mode][i];
            initialize_word(voice, (uint8_t)i, (uint16_t)((unsigned)word[0] * 256 + word[1]));
        }
        initialize_word(voice, 7, 0);
        initialize_word(voice, output_slots[mode][0], 0);
        initialize_word(voice, output_slots[mode][1], 32);
    } else {
        for (unsigned i = 0; i < sizeof(mute_slots[0]); ++i)
            initialize_word(voice, mute_slots[mode][i], 0);
    }
    for (unsigned i = 0; i < sizeof(fixed_values) / sizeof(fixed_values[0]); ++i)
        initialize_word(voice, fixed_slots[mode != 0][i], fixed_values[i]);
    return 0;
}

int fmpm_coefficients_deliver(struct fmpm_dsp *voice, const struct fmpm_coefficient_write *writes, size_t count)
{
    for (size_t i = 0; i < count; ++i)
        if (fmpm_coefficient_parameter(voice->mode, writes[i].slot) < 0)
            return -1;

    for (size_t i = 0; i < count; ++i) {
        unsigned index = (unsigned)fmpm_coefficient_parameter(voice->mode, writes[i].slot);
        int32_t word = signed_coefficient(writes[i].word);
        if (index == 0x66 || index == 0x82) {
            dsp_store(voice, index == 0x66 ? 0xc0093e10u : 0xc0093e0cu, (uint32_t)word, 4);
            bool pressure_gate = dsp_load(voice, 0xc0093e04u, 4) != 0;
            if ((index == 0x82) == pressure_gate)
                dsp_store(voice, 0xc0093e00u, word != 0, 4);
        }
        bool smoothed = (dsp_load(voice, 0xc0093ec0u + index, 1) & 0x80) == 0;
        fmpm_dsp_parameter(voice, index, (float)word / 32768.0f, smoothed);
        if (!smoothed && index >= 0x9b && index <= 0xa2)
            dsp_store(voice, 0xc0093aecu + 4 * index, (uint32_t)word, 4);
    }
    return 0;
}

/* The Yamaha coefficient bus rounds to binary32 toward negative infinity.
 * Remove the bits a binary32 conversion would otherwise round to nearest. */
static uint32_t eq_input_word(uint32_t word, unsigned section)
{
    bool negative = (word >> 31) != 0;
    uint32_t magnitude = negative ? 0u - word : word;
    negative ^= section == 1 || section == 4;
    if (magnitude > (UINT32_C(1) << 24)) {
        unsigned shift = 8u - (unsigned)__builtin_clz(magnitude);
        uint32_t step = UINT32_C(1) << shift;
        if (negative && (magnitude & (step - 1)) != 0)
            magnitude += step;
        magnitude &= ~(step - 1);
    }
    float scaled = (float)magnitude * (section == 4 ? 0x1p-34f : 0x1p-31f);
    return float_bits(negative ? -scaled : scaled);
}

int fmpm_dsp_write_eq(struct fmpm_dsp *voice, unsigned band, const uint32_t coefficients[5])
{
    if (band >= 5)
        return -1;
    for (unsigned i = 0; i < 5; ++i)
        dsp_store(voice, 0xc0093cf0u + band * 20 + i * 4, eq_input_word(coefficients[i], i), 4);
    return 0;
}

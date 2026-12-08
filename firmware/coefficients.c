#include "coefficients.h"
#include "fixed.h"

_Static_assert(sizeof(struct fmpm_coefficient_tables) == 16640, "Packed coefficient table format");

static uint16_t be16(const uint8_t bytes[2])
{
    return (uint16_t)((unsigned)bytes[0] * 256 + bytes[1]);
}

static uint32_t be32(const uint8_t bytes[4])
{
    return ((uint32_t)be16(bytes) << 16) | be16(bytes + 2);
}

static int half_floor(int value, int divisor)
{
    return value / divisor - (value < 0 && value % divisor != 0);
}

struct fmpm_eq_settings fmpm_eq_settings(const struct fmpm_preset *preset, unsigned band)
{
    static const uint8_t part_index[] = {0x6a, 0x6a, 0, 0x6b, 0x6b};
    static const uint8_t divisor[] = {2, 4, 1, 4, 2};
    if (band >= 5)
        return (struct fmpm_eq_settings){0};
    unsigned base = 0x305 + 3 * band;
    unsigned gain = preset->element[base + 2];
    int offset = band == 2 ? 0 : (preset->part[part_index[band]] & 127) - 64;
    int adjusted = (int)(gain & 63) - (int)(gain & 64) + 64 + half_floor(offset, divisor[band]);
    return (struct fmpm_eq_settings){
        preset->element[base] & 127, preset->element[base + 1] & 127,
        (uint8_t)(adjusted < 0 ? 0 : adjusted > 127 ? 127 : adjusted),
    };
}

/* H8 02878c: each partial product truncates separately. */
static uint32_t product(uint32_t x, uint32_t y)
{
    uint32_t upper = (x >> 16) * 2, lower = x & 0xffff;
    uint32_t y_upper = y >> 16, y_lower = y & 0xffff;
    uint32_t cross = (upper * y_lower + ((lower * y_lower) >> 15)) >> 16;
    return cross + upper * y_upper + ((lower * y_upper) >> 15);
}

static uint32_t scaled16(uint32_t value, uint16_t scale)
{
    return (value >> 16) * 2 * scale + (((value & 0xffff) * scale) >> 15);
}

static uint32_t signed_product(uint32_t positive, uint32_t negative, uint32_t normalization)
{
    if (positive >= negative)
        return product(positive - negative, normalization);
    return 0u - product(negative - positive, normalization);
}

static uint32_t reciprocal(const struct fmpm_coefficient_tables *tables, uint32_t denominator, bool boost)
{
    uint32_t index = denominator >> 23;
    uint32_t fraction = (denominator - (index << 23)) << (boost ? 2 : 4);
    const uint8_t *base = tables->eq_reciprocal + (boost ? 0u : 0x1400u) + index * 4;
    uint32_t result = be32(base), power = fraction;
    for (unsigned order = 1; order < (boost ? 5u : 8u); ++order) {
        uint32_t term = product(be32(base + order * 1024), power);
        result = (order & 1) ? result - term : result + term;
        power = product(power, fraction);
    }
    return result;
}

void fmpm_eq_generate(const struct fmpm_coefficient_tables *tables,
                      const struct fmpm_envelope_tables *envelope_tables,
                      struct fmpm_eq_settings settings, uint32_t coefficients[5])
{
    uint32_t pole = be32(tables->eq_pole[settings.frequency & 127]);
    uint32_t damping = scaled16(pole, fmpm_attenuation(envelope_tables, (settings.resonance & 127u) * 43));
    uint32_t pole_squared = product(pole, pole);
    uint16_t gain_scale = be16(tables->eq_gain[settings.gain & 127]);
    uint32_t gain_damping = scaled16(damping, gain_scale) << 1;
    bool boost = (settings.gain & 127) >= 64;
    uint32_t denominator = boost ? (damping >> 1) + (pole_squared >> 2) : gain_damping + (pole_squared >> 4);
    uint32_t normalization = reciprocal(tables, denominator, boost);
    uint32_t symmetric = (pole_squared >> 4) + 0x08000000u;
    coefficients[0] = product(symmetric + (boost ? gain_damping : damping >> 3), normalization);
    coefficients[1] = product(0x80000000u - pole_squared, normalization) >> 3;
    coefficients[2] = boost ? signed_product(symmetric, gain_damping, normalization)
                            : product(symmetric - (damping >> 3), normalization);
    coefficients[3] = coefficients[1];
    coefficients[4] = boost ? product((pole_squared >> 1) - damping + 0x40000000u, normalization)
                            : signed_product(symmetric, gain_damping, normalization) << 3;
}

int fmpm_eq_writes(unsigned mode, unsigned band, const uint32_t coefficients[5],
                   struct fmpm_coefficient_write writes[10])
{
    static const uint8_t slots[2][5] = {
        {0x0a, 0x5a, 0x6a, 0xcc, 0xdf}, {0x0a, 0x60, 0x6d, 0xc3, 0xd3},
    };
    if (mode > 1 || band >= 5)
        return -1;
    uint8_t slot = slots[mode][band];
    uint32_t b0 = coefficients[0], b1 = 0u - coefficients[1], b2 = coefficients[2];
    uint32_t a1 = coefficients[3], a2 = 0u - coefficients[4];
    if (band < 2) {
        const uint32_t values[] = {b2, b1, b0, a1, (uint32_t)fmpm_floor_shift(fmpm_signed32(a2), 3)};
        for (unsigned i = 0; i < 5; ++i) {
            writes[i] = (struct fmpm_coefficient_write){(uint8_t)(slot + i), (uint16_t)((values[i] >> 1) & 0x7fff)};
            writes[i + 5] = (struct fmpm_coefficient_write){(uint8_t)(slot + 5 + i), (uint16_t)(values[i] >> 16)};
        }
        return 10;
    }

    unsigned numerator_shift = band == 2 ? 13u : band == 3 ? 15u : 16u;
    unsigned feedback_shift = band == 4 ? 14u : 13u;
    uint32_t numerator = band == 2 ? b0 - 0x10000000u : b0;
    const uint32_t values[] = {b2 >> numerator_shift, b1 >> numerator_shift,
                               numerator >> numerator_shift, a1 >> feedback_shift, a2 >> 15};
    for (unsigned i = 0; i < 5; ++i)
        writes[i] = (struct fmpm_coefficient_write){(uint8_t)(slot + i), (uint16_t)values[i]};
    return 5;
}

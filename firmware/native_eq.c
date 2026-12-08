#include "insert.h"

static unsigned rounding_mask(const struct fmpm_eq_tables *tables,
                               unsigned gain, unsigned frequency, unsigned width)
{
    unsigned key = ((gain - 52u) << 13) | (frequency << 7) | width;
    unsigned left = 0, right = tables->correction_count;
    while (left < right) {
        unsigned mid = left + (right - left) / 2;
        uint32_t record = tables->corrections[mid];
        unsigned candidate = record >> 10;
        if (candidate < key)
            left = mid + 1;
        else if (candidate > key)
            right = mid;
        else
            return record & 1023u;
    }
    return 0;
}

static uint16_t coefficient_word(float coefficient, float scale, unsigned correction)
{
    float scaled = coefficient * scale;
    int word = (int)scaled;
    float fraction = scaled - (float)word;
    word += (fraction >= 0.5f) - (fraction <= -0.5f);
    return (uint16_t)(word + (int)(correction & 1u) - (int)((correction >> 1) & 1u));
}

static void band_words(const struct fmpm_eq_tables *tables, unsigned gain, unsigned frequency,
                       unsigned width, bool high, float scale, const uint8_t slots[5], uint16_t *words)
{
    bool cut = gain < 64;
    float boost = tables->gain[cut ? 64 - gain : gain - 64];
    float numerator_gain = cut ? 1.0f : boost;
    float denominator_gain = cut ? boost : 1.0f;
    float tangent = tables->tangent[frequency - 4];
    float coefficients[5];
    if (width) {
        float squared = tangent * tangent;
        float q_term = tangent / ((float)width / 10.0f);
        float n = q_term * numerator_gain;
        float d = q_term * denominator_gain;
        float denominator = 1.0f + (squared + d);
        coefficients[0] = (1.0f + (squared + n)) / denominator;
        coefficients[1] = (2.0f * squared - 2.0f) / denominator;
        coefficients[2] = (1.0f + (squared - n)) / denominator;
        coefficients[3] = -coefficients[1];
        coefficients[4] = ((d - squared) - 1.0f) / denominator;
    } else {
        float n = high ? numerator_gain : tangent * numerator_gain;
        float d = high ? denominator_gain : tangent * denominator_gain;
        float unit = high ? tangent : 1.0f;
        float denominator = unit + d;
        coefficients[0] = (unit + n) / denominator;
        coefficients[1] = (high ? unit - n : n - unit) / denominator;
        coefficients[3] = (high ? d - unit : unit - d) / denominator;
    }
    unsigned mask = high ? 0 : rounding_mask(tables, gain, frequency, width);
    for (unsigned i = 0; i < 5; ++i)
        if (slots[i])
            words[slots[i]] = coefficient_word(coefficients[i], scale, mask >> (2 * i));
}

static bool native_eq_words(const struct fmpm_eq_tables *tables, const uint8_t p[7],
                            uint16_t *words, bool stereo)
{
    if (p[0] < 52 || p[0] > 76 || p[1] < 14 || p[1] > 54 || p[2] < 52 || p[2] > 76 ||
        p[3] < 10 || p[3] > 120 || p[4] < 52 || p[4] > 76 ||
        p[5] < 4 || p[5] > 40 || p[6] < 28 || p[6] > 58)
        return false;
    static const uint8_t low[5] = {6, 5, 0, 3, 0};
    static const uint8_t mid[5] = {12, 11, 10, 9, 8};
    static const uint8_t high[5] = {18, 17, 0, 15, 0};
    static const uint8_t stereo_low[5] = {0x0e, 0x0d, 0, 0x0c, 0};
    static const uint8_t stereo_mid[5] = {0x15, 0x14, 0x13, 0x12, 0x11};
    static const uint8_t stereo_high[5] = {0x1e, 0x1d, 0, 0x1c, 0};
    band_words(tables, p[0], p[5], 0, false, 16384.0f, stereo ? stereo_low : low, words);
    band_words(tables, p[2], p[1], p[3], false, 16384.0f, stereo ? stereo_mid : mid, words);
    band_words(tables, p[4], p[6], 0, true, stereo ? 8192.0f : 2048.0f,
               stereo ? stereo_high : high, words);
    return true;
}


bool fmpm_native_eq_words(const struct fmpm_eq_tables *tables, const uint8_t p[7],
                          uint16_t words[FMPM_NATIVE_INSERT_WORDS])
{
    return native_eq_words(tables, p, words, false);
}

bool fmpm_native_stereo_eq_words(const struct fmpm_eq_tables *tables, const uint8_t p[7],
                                 uint16_t words[FMPM_NATIVE_CHORUS_WORDS])
{
    return native_eq_words(tables, p, words, true);
}

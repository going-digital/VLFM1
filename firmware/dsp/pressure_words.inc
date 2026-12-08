/* Reconstruct quantized pressure table words with local Chebyshev fits. */
static const struct {
    uint16_t first, last;
    float coefficients[6];
} pressure_segments[] = {
#include "pressure_polynomials.inc"
};

static int16_t pressure_word(uint32_t address)
{
    size_t first = 0, end = sizeof(pressure_segments) / sizeof(pressure_segments[0]);
    while (first < end) {
        size_t middle = first + (end - first) / 2;
        if (address > pressure_segments[middle].last)
            first = middle + 1;
        else
            end = middle;
    }
    const float *coefficients = pressure_segments[first].coefficients;
    float position = (float)(address - pressure_segments[first].first);
    float length = (float)(pressure_segments[first].last - pressure_segments[first].first);
    float t = length == 0.0f ? 0.0f : 2.0f * position / length - 1.0f;
    float previous = 0.0f, older = 0.0f;
    for (unsigned degree = 5; degree > 0; --degree) {
        float next = 2.0f * t * previous - older + coefficients[degree];
        older = previous;
        previous = next;
    }
    float value = t * previous - older + coefficients[0] + 0.5f;
    if (value <= -32768.0f)
        return INT16_MIN;
    if (value >= 32767.0f)
        return INT16_MAX;
    int32_t word = (int32_t)value;
    word -= (float)word > value;
    return (int16_t)word;
}

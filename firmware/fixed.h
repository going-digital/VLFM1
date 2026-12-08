#ifndef FMPM_FIXED_H
#define FMPM_FIXED_H

#include <stdint.h>

static inline int32_t fmpm_floor_shift(int32_t value, unsigned bits)
{
    int32_t divisor = INT32_C(1) << bits;
    return value / divisor - (value < 0 && value % divisor != 0);
}

static inline int32_t fmpm_clamp(int32_t value, int32_t low, int32_t high)
{
    return value < low ? low : value > high ? high : value;
}

static inline int16_t fmpm_signed16(uint16_t word)
{
    return word <= INT16_MAX ? (int16_t)word : (int16_t)((int32_t)word - 65536);
}

static inline int32_t fmpm_signed32(uint32_t word)
{
    return word <= INT32_MAX ? (int32_t)word : -1 - (int32_t)~word;
}

static inline int32_t fmpm_wrap_add(int32_t first, int32_t second)
{
    return fmpm_signed32((uint32_t)first + (uint32_t)second);
}

static inline uint16_t fmpm_be16(const uint8_t value[2])
{
    return (uint16_t)((unsigned)value[0] * 256 + value[1]);
}

static inline int16_t fmpm_narrow(int32_t value)
{
    return fmpm_signed16((uint16_t)value);
}

static inline int32_t fmpm_offset(uint8_t value)
{
    return (value & 127) - 64;
}

static inline int32_t fmpm_signed7(uint8_t value)
{
    return (value & 63) - (value & 64);
}

static inline int32_t fmpm_signed8(uint8_t value)
{
    return ((int)value & 127) - ((int)value & 128);
}

#endif

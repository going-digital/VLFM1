#include "pitch.h"

_Static_assert(sizeof(struct fmpm_pitch_tables) == 12544, "Packed pitch table format");

static int32_t shift_down(int32_t value, unsigned bits)
{
    int32_t divisor = INT32_C(1) << bits;
    return value / divisor - (value < 0 && value % divisor != 0);
}

static int32_t clamp(int32_t value, int32_t low, int32_t high)
{
    return value < low ? low : value > high ? high : value;
}

static int16_t narrow(int32_t value)
{
    uint16_t bits = (uint16_t)value;
    return bits <= INT16_MAX ? (int16_t)bits : (int16_t)((int32_t)bits - 65536);
}

static uint16_t word(const uint8_t bytes[2])
{
    return (uint16_t)((unsigned)bytes[0] * 256 + bytes[1]);
}

uint8_t fmpm_wx_lip_step(uint8_t current, uint8_t target)
{
    /* H8 0018B6 approaches the target by one quarter of the signed
     * difference, rounded down with a minimum upward step of one. */
    int32_t distance = (int32_t)target - current;
    int32_t step = distance > 0 && distance < 4 ? 1 : shift_down(distance, 2);
    return (uint8_t)(current + step);
}

uint16_t fmpm_wx_lip_bend(uint8_t position)
{
    unsigned fine = (position & 63) * 2;
    return (uint16_t)(position * 128 + fine);
}

struct fmpm_pitch_base fmpm_pitch_base(const struct fmpm_preset *preset,
                                       const struct fmpm_envelope_tables *tables,
                                       uint8_t key, int16_t detune)
{
    key &= 127;
    unsigned address = 0x3ebu + (unsigned)key * 2;
    int32_t exponent = (int32_t)preset->element[address] * 128 | preset->element[address + 1];
    exponent = narrow(exponent + shift_down((int32_t)detune * preset->element[0x4eb + key], 6));
    uint32_t period = 0x7fffffffu;
    if (exponent > 0) {
        uint32_t mantissa = (uint32_t)word(tables->attenuation[(uint32_t)exponent & 1023]) << 16;
        period = mantissa >> (exponent >> 10);
    }
    return (struct fmpm_pitch_base){
        .period = (int32_t)(period >> 15),
        .fine = narrow(shift_down((int32_t)detune * 0x5553, 15)),
    };
}

int16_t fmpm_pitch_embouchure(const struct fmpm_preset *preset, const uint8_t sources[128])
{
    return fmpm_sampled_embouchure(preset, fmpm_read_sources(preset, sources));
}

int16_t fmpm_sampled_embouchure(const struct fmpm_preset *preset, struct fmpm_modulation_sources sources)
{
    const uint8_t *part = preset->part;
    int32_t sum = sources.wheel * ((part[0x1d] & 127) - 64) +
                  sources.aftertouch * ((part[0x46] & 127) - 64) +
                  sources.assignable * ((part[0x53] & 127) - 64);
    int32_t base = narrow(shift_down(narrow(sum) * INT32_C(2775), 12));
    int32_t bend = sources.bend;
    int32_t offset = (part[bend < 0 ? 0x68 : 0x23] & 127) - 64;
    int32_t correction = shift_down(bend * (bend < 0 ? -offset : offset) * 683, 16);
    return (int16_t)clamp(narrow(base + correction), -2048, 2048);
}

int fmpm_primary_delay(const struct fmpm_preset *preset,
                        const struct fmpm_preset_tables *preset_tables,
                        const struct fmpm_envelope_tables *envelope_tables,
                        const struct fmpm_pitch_tables *pitch_tables,
                        uint8_t key, struct fmpm_pitch_base base,
                        int16_t controller_embouchure, uint8_t pressure,
                        int16_t vibrato_embouchure, int16_t envelope_embouchure,
                        struct fmpm_pitch_delay *delay)
{
    int16_t sustain, pressure_pitch, length;
    if (fmpm_preset_curve(preset, preset_tables, 49, key, 0, &sustain) != 0 ||
        fmpm_preset_curve(preset, preset_tables, 68, key, 0, &pressure_pitch) != 0 ||
        fmpm_preset_curve(preset, preset_tables, 14, key, 0, &length) != 0 ||
        length < 0 || length > 127)
        return -1;

    int32_t neutral = shift_down((int32_t)sustain * (sustain + 131), 8);
    int32_t correction = shift_down(narrow((neutral - pressure) * pressure_pitch), 7);
    int32_t embouchure = clamp((int32_t)controller_embouchure + vibrato_embouchure + envelope_embouchure + correction, -2047, 2048);
    unsigned row = (unsigned)clamp(key + shift_down((int32_t)controller_embouchure * 12, 10) - 48, 0, 48);
    int32_t compensation = narrow(word(pitch_tables->compensation[row][length]));
    if (preset->element[0x121] != 0)
        compensation = shift_down(compensation, 1);
    uint16_t gain = fmpm_attenuation(envelope_tables, (unsigned)(embouchure + 2047));
    uint32_t bits = ((uint32_t)base.period + (uint32_t)compensation) * gain;
    int32_t product = bits <= INT32_MAX ? (int32_t)bits : -1 - (int32_t)~bits;
    int32_t argument = shift_down(product, 13) - compensation;
    unsigned biased = (unsigned)clamp(argument - 128, 0, 65535);
    *delay = (struct fmpm_pitch_delay){
        .argument = argument, .embouchure = (int16_t)embouchure, .compensation = (int16_t)compensation,
        .fraction = (uint16_t)((biased & 1) << 14), .coarse = (uint16_t)(biased >> 1),
    };
    return 0;
}

#include "modulation.h"
#include "fixed.h"

_Static_assert(sizeof(struct fmpm_lfo_tables) == 7512, "Packed LFO table format");

struct fmpm_modulation_sources fmpm_read_sources(const struct fmpm_preset *preset, const uint8_t sources[128])
{
    return (struct fmpm_modulation_sources){
        sources[1], sources[96], sources[preset->part[0x52] & 127],
        (int16_t)(sources[98] * 128 + sources[99] - 8192),
    };
}

static int32_t pitch_level_offset(uint8_t value)
{
    int32_t offset = fmpm_offset(value);
    return (offset > 0 ? offset + 1 : offset) * 256;
}

static int32_t envelope_change(int32_t level, int32_t target, int16_t rate)
{
    int32_t difference = fmpm_signed32((uint32_t)target - (uint32_t)level);
    return fmpm_wrap_add(level, fmpm_floor_shift(difference, 15) * rate);
}

int fmpm_pitch_envelope_init(struct fmpm_pitch_envelope *env, const struct fmpm_preset *preset,
                             const struct fmpm_preset_tables *presets,
                             const struct fmpm_envelope_tables *envelopes, uint8_t key, uint8_t velocity)
{
    int16_t values[7];
    for (unsigned i = 0; i < 7; ++i)
        if (fmpm_preset_curve(preset, presets, 51 + i, key, 0, &values[i]) != 0)
            return -1;
    int32_t weight = fmpm_floor_shift(2032 - (127 - velocity) * preset->element[0x35d], 3);
    /* H8 02C29E chooses the envelope polarity from the peak curve. */
    bool inverted = values[3] < 0;
    int32_t initial = values[1] * weight + pitch_level_offset(preset->part[0x62]);
    int32_t peak = values[3] * weight;
    int32_t sign = inverted ? -16384 : 16384;
    initial = fmpm_signed32((uint32_t)initial * (uint32_t)sign);
    peak = fmpm_signed32((uint32_t)peak * (uint32_t)sign);
    int32_t difference = fmpm_signed32((uint32_t)peak - (uint32_t)initial);
    *env = (struct fmpm_pitch_envelope){
        .level = initial, .peak = peak, .inverted = inverted,
        .hold = fmpm_narrow(fmpm_floor_shift(values[0] * (values[0] + 75), 6)),
        .targets = {
            initial, fmpm_wrap_add(fmpm_wrap_add(peak, fmpm_floor_shift(difference, 1)), fmpm_floor_shift(difference, 4)),
            0, fmpm_signed32((uint32_t)values[6] * 4194304u + (uint32_t)pitch_level_offset(preset->part[0x64]) * 16384u),
        },
    };
    static const uint8_t rate_index[] = {2, 4, 5};
    int32_t velocity_offset = (127 - velocity) * fmpm_signed7(preset->element[0x35e]) * 2;
    for (unsigned stage = 1; stage <= 3; ++stage) {
        bool release = stage == 3;
        int32_t exponent = 96 * (127 - values[rate_index[stage - 1]]) - 1024 + (release ? 0 : velocity_offset);
        int32_t offset = fmpm_offset(preset->part[release ? 0x65 : 0x63]);
        env->rates[stage] = fmpm_envelope_rate(envelopes, exponent, offset, release ? 3u : 0u);
    }
    return 0;
}

void fmpm_pitch_envelope_release(struct fmpm_pitch_envelope *env)
{
    env->stage = 3;
    if (env->inverted)
        env->level = fmpm_signed32(0u - (uint32_t)env->level);
    env->inverted = env->targets[3] > env->level;
    if (env->inverted) {
        env->level = fmpm_signed32(0u - (uint32_t)env->level);
        env->targets[3] = fmpm_signed32(0u - (uint32_t)env->targets[3]);
    }
}

struct fmpm_pitch_modulation fmpm_pitch_envelope_step(struct fmpm_pitch_envelope *env,
                                                      const struct fmpm_preset *preset)
{
    if (env->stage == 0) {
        int16_t previous = env->hold;
        env->hold = fmpm_narrow((int32_t)previous - 1);
        if (previous < 0)
            env->stage = 1;
    } else {
        env->level = envelope_change(env->level, env->targets[env->stage], env->rates[env->stage]);
        if (env->stage == 1) {
            bool crossed = env->targets[0] < env->peak ? env->level >= env->peak : env->level <= env->peak;
            if (crossed) {
                env->level = env->peak;
                env->stage = 2;
            }
        }
    }
    if (env->stage >= 2 && env->level < env->targets[env->stage])
        env->level = env->targets[env->stage];
    int16_t value = fmpm_narrow(fmpm_floor_shift(env->level, 15));
    if (env->inverted)
        value = fmpm_narrow(-(int32_t)value);
    return (struct fmpm_pitch_modulation){
        fmpm_narrow(fmpm_floor_shift(value * (int32_t)preset->element[0x382], 13)),
        fmpm_narrow(fmpm_floor_shift(value * (int32_t)preset->element[0x383], 9)),
    };
}

int fmpm_vibrato_init(struct fmpm_vibrato *state, const struct fmpm_preset *preset,
                      const struct fmpm_preset_tables *presets, const struct fmpm_envelope_tables *envelopes,
                      const struct fmpm_lfo_tables *tables, uint8_t key)
{
    int16_t delay, fade;
    if (fmpm_preset_curve(preset, presets, 58, key, 0, &delay) != 0 ||
        fmpm_preset_curve(preset, presets, 59, key, 0, &fade) != 0)
        return -1;
    int32_t hold = fmpm_floor_shift(delay * (delay + 75), 6);
    int32_t delay_offset = fmpm_offset(preset->part[0x17]);
    int32_t limit = tables->delay[delay_offset + 64] * 4;
    if ((delay_offset > 0 && hold < limit) || (delay_offset < 0 && hold > limit))
        hold = limit;

    int32_t amount = fmpm_floor_shift(fade * (fade + 131), 8);
    int32_t depth_offset = fmpm_offset(preset->part[0x16]);
    if (depth_offset != 0) {
        int16_t scale = fmpm_signed16(fmpm_be16(tables->depth[depth_offset + 64]));
        int32_t adjustment = fmpm_floor_shift(fmpm_narrow(scale * (int32_t)preset->element[0x38e]), 5);
        if (adjustment > 0) {
            if (amount < adjustment)
                amount = adjustment;
        } else {
            amount += fmpm_floor_shift(adjustment, 1);
        }
    }
    unsigned exponent = (unsigned)fmpm_clamp(96 * (31 + fmpm_floor_shift(delay, 1)) - 1024, 0, 0x3800);
    *state = (struct fmpm_vibrato){
        .delay = (int16_t)hold, .remaining = (int16_t)hold,
        .target = fmpm_clamp(amount, 0, 127) * 8388608,
        .rate = (int16_t)fmpm_attenuation(envelopes, exponent),
    };
    return 0;
}

void fmpm_vibrato_release(struct fmpm_vibrato *state)
{
    state->stage = 3;
}

static int32_t vibrato_envelope(struct fmpm_vibrato *state)
{
    if (state->stage < 2) {
        int16_t previous = state->remaining;
        state->remaining = fmpm_narrow((int32_t)previous - 1);
        if (previous < 0)
            state->stage = 2;
    } else {
        if (state->stage == 3) {
            state->level = envelope_change(state->level, 0, 8192);
            if (state->level <= 0) {
                state->level = 0;
                state->stage = 0;
                state->remaining = state->delay;
            }
        }
        if (state->stage >= 2)
            state->level = envelope_change(state->level, state->stage == 2 ? state->target : 0,
                                           state->stage == 2 ? state->rate : 8192);
    }
    state->level = fmpm_clamp(state->level, 0, FMPM_ENVELOPE_MAX);
    return fmpm_floor_shift(state->level, 23);
}

#if defined(FMPM_FM1) && !defined(PLAT_HOST)
/* Keep PI32v2's widening multiply for division away from adjacent table loads. */
__attribute__((noinline))
#endif
static int32_t vibrato_control(int32_t scaled_depth)
{
    return scaled_depth / 1280;
}

int fmpm_vibrato_step(struct fmpm_vibrato *state, const struct fmpm_preset *preset,
                      const struct fmpm_preset_tables *presets, const struct fmpm_lfo_tables *tables,
                      uint8_t key, struct fmpm_modulation_sources sources, struct fmpm_vibrato_output *output)
{
    int16_t speed;
    if (fmpm_preset_curve(preset, presets, 60, key, 0, &speed) != 0)
        return -1;
    const uint8_t *part = preset->part, *element = preset->element;
    int32_t bend = fmpm_floor_shift(sources.bend, 6);
    int16_t depth = fmpm_narrow(sources.wheel * part[0x20] + sources.aftertouch * part[0x49] +
                                sources.assignable * part[0x56] + (bend < 0 ? -bend : bend) * part[0x26]);
    int32_t control = fmpm_clamp(vibrato_control(depth * (int32_t)element[0x38e]), 0, 127);
    int32_t frequency = fmpm_narrow(speed * 8 + fmpm_floor_shift(element[0x399] * control, 2) + 341);
    unsigned offset = part[0x15] & 127;
    int32_t limit = fmpm_signed16(fmpm_be16(tables->speed[offset]));
    if ((offset < 64 && frequency > limit) || (offset > 64 && frequency < limit))
        frequency = limit;
    if (frequency < 0)
        return -1;
    unsigned increment_index = (unsigned)fmpm_clamp(frequency, 0, 0x554);
    int32_t increment = fmpm_signed16(fmpm_be16(tables->increment[increment_index])) * 2;
    if (increment > 0x7f23)
        increment = 0x7f23;
    state->phase = (uint16_t)(state->phase + increment);
    int32_t wave = fmpm_signed8(tables->waveform[state->phase >> 4]);
    int32_t envelope = vibrato_envelope(state);
    int32_t amount = control > envelope ? control : envelope;
    int32_t bias = fmpm_signed8((uint8_t)((element[0x392] & 1) * 128 + (element[0x393] & 127)));
    int32_t shaped = fmpm_floor_shift(fmpm_narrow((wave + bias) * amount), 7);
    *output = (struct fmpm_vibrato_output){
        .pitch = (int16_t)fmpm_floor_shift(fmpm_narrow(shaped * element[0x38f]), 8),
        .embouchure = fmpm_narrow(fmpm_floor_shift((int32_t)fmpm_narrow(shaped * element[0x390]) * 171, 14)),
        .pressure = (uint8_t)fmpm_clamp(127 + fmpm_floor_shift(fmpm_narrow(shaped * element[0x391]), 7), 0, 127),
        .waveform = (int16_t)wave, .amount = (uint8_t)amount,
    };
    return 0;
}

int16_t fmpm_resonator_envelope(const struct fmpm_preset *preset, int32_t level)
{
    uint8_t encoded = (uint8_t)((preset->element[0x3c3] & 1) * 128 + (preset->element[0x3c4] & 127));
    int32_t depth = fmpm_clamp(fmpm_signed8(encoded) + 2 * fmpm_offset(preset->part[0x69]), -127, 127);
    return fmpm_narrow(fmpm_floor_shift(fmpm_narrow(fmpm_floor_shift(level, 15)) * depth, 9));
}

int fmpm_resonator_cutoff(const struct fmpm_preset *preset, const struct fmpm_preset_tables *presets,
                          const struct fmpm_envelope_tables *envelopes, const struct fmpm_lfo_tables *tables,
                          const struct fmpm_modulation_tables *controls, uint8_t key, int16_t fine,
                          const uint8_t sources[128], int16_t waveform, int16_t envelope, bool soft_pedal, uint16_t *word)
{
    int16_t value;
    if (fmpm_preset_curve(preset, presets, 41, key, 0, &value) != 0)
        return -1;
    struct fmpm_modulation_sources input = fmpm_read_sources(preset, sources);
    const uint8_t *part = preset->part;
    int32_t base = preset->element[0x2e1] == 1 ? 4092 - value * 64 - (key - 69) * 85 : (127 - value) * 64;
    int32_t assigned = fmpm_assigned_control(controls, preset->element, sources, 0x0f, FMPM_MOD_AMOUNT, soft_pedal);
    int32_t direct = fmpm_narrow(input.wheel * fmpm_offset(part[0x1e]) +
                                  input.aftertouch * fmpm_offset(part[0x47]) +
                                  input.assignable * fmpm_offset(part[0x54]) +
                                  fmpm_floor_shift(input.bend * fmpm_offset(part[0x24]), 6));
    uint16_t sum = (uint16_t)(input.wheel * part[0x21] + input.aftertouch * part[0x4a] + input.assignable * part[0x57]);
    int32_t bend = fmpm_floor_shift(input.bend, 8);
    int32_t depth = (sum >> 10) + fmpm_floor_shift((bend < 0 ? -bend : bend) * part[0x27], 8);
    unsigned index = (unsigned)fmpm_clamp(depth, 0, 22);
    int32_t lfo = fmpm_narrow(fmpm_floor_shift(waveform * (int32_t)fmpm_be16(tables->filter_depth[index]), 8));
    int32_t key_scale = (key - preset->extra[0x19]) * fmpm_offset(preset->extra[0x1a]) * 32 / 12;
    if (key_scale > 0)
        key_scale = 0;
    int32_t exponent = fmpm_narrow(base - fine) - assigned * 64 - envelope - fmpm_offset(part[0x18]) * 64 - lfo - direct - key_scale;
    *word = fmpm_attenuation(envelopes, (unsigned)fmpm_clamp(exponent, 0, 32767));
    return 0;
}

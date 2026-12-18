/* Scalar playback of the recovered native Delay L/R tap schedule. */
#include "delay_lr.h"
#include "delay_stereo.h"
#include "effect_filter.h"
#include "memory.h"

static float native_word(const uint16_t *words, unsigned slot, float scale)
{
    int value = words[slot - 0x38];
    if (value > INT16_MAX)
        value -= UINT16_MAX + 1;
    return (float)value * scale;
}

static inline void native_input_filter(float filter[2][3], const uint16_t *words)
{
    const float q13 = 1.0f / 8192.0f, q14 = 1.0f / 16384.0f;
    filter[0][0] = native_word(words, 0x51, q13);
    filter[0][1] = native_word(words, 0x52, q13);
    filter[0][2] = native_word(words, 0x50, q13);
    filter[1][0] = native_word(words, 0x3c, q14);
    filter[1][1] = native_word(words, 0x3d, q14);
    filter[1][2] = native_word(words, 0x3b, q14);
}

void fmpm_delay_lr_native_filters(struct fmpm_delay_lr_config *config,
                                  const uint16_t words[FMPM_DELAY_LR_NATIVE_WORDS])
{
    const float q14 = 1.0f / 16384.0f;
    for (unsigned channel = 0; channel < 2; ++channel) {
        native_input_filter(config->input_filter[channel], words);
        // The H8 has already multiplied both damping taps by the feedback
        // gain. Keep that quantization and avoid a second gain multiplication.
        config->feedback_filter[channel][0] = native_word(words, 0x57, q14);
        config->feedback_filter[channel][1] = native_word(words, 0x6f, q14);
        config->feedback_gain[channel] = 1.0f;
    }
}

void fmpm_delay_lcr_native_filters(struct fmpm_delay_lr_config *config,
                                   const uint16_t words[FMPM_DELAY_LR_NATIVE_WORDS], const float wet[2])
{
    const float q14 = 1.0f / 16384.0f, q15 = 1.0f / 32768.0f;
    for (unsigned channel = 0; channel < 2; ++channel)
        native_input_filter(config->input_filter[channel], words);
    config->input_right = native_word(words, 0x38, q14);
    config->feedback_filter[0][0] = native_word(words, 0x4d, q14);
    config->feedback_filter[0][1] = native_word(words, 0x4e, q14);
    config->feedback_filter[1][0] = 0;
    config->feedback_filter[1][1] = 0;
    config->feedback_gain[0] = native_word(words, 0x5d, q15);
    config->feedback_gain[1] = 0;
    config->taps[0][0] = 0;
    config->taps[0][1] = wet[0] * native_word(words, 0x43, q15);
    config->taps[0][2] = wet[0] * native_word(words, 0x45, q15);
    config->taps[1][0] = wet[1] * native_word(words, 0x62, q15);
    config->taps[1][1] = 0;
    config->taps[1][2] = wet[1] * native_word(words, 0x63, q15);
}

/* H8 delay cutoff coefficients. The input coefficient is half the sum
 * (HPF) or difference (LPF), with one additional step at the listed codes. */
static const int16_t highpass_pole[] = {
    8169, 8166, 8163, 8159, 8155, 8150, 8145, 8140, 8134, 8127, 8119, 8111, 8099,
    8088, 8076, 8065, 8047, 8030, 8007, 7985, 7962, 7934, 7905, 7872, 7832, 7788,
    7738, 7683, 7628, 7563, 7488, 7413, 7308, 7204, 7101, 6999, 6899, 6702, 6509,
    6321, 6137, 5956, 5693, 5437, 5107, 4788, 4480, 4108, 3749, 3334, 2867, 2415, 1793,
};
static const int16_t lowpass_pole[] = {
    14201, 13998, 13798, 13403, 13018, 12642, 12273, 11913, 11385, 10874, 10214, 9576,
    8960, 8216, 7498, 6667, 5733, 4831, 3586, 2380, 1198, 29, -1140, -3525, -6063, -8884, -12182,
};

void fmpm_delay_mix_codes(unsigned balance, uint8_t codes[2])
{
    /* The louder side is unity through the center of the balance range. */
    static const uint8_t attenuation[] = {
        0, 0, 1, 2, 3, 3, 4, 5, 6, 7, 8, 8, 9, 10,
        11, 12, 13, 14, 15, 16, 17, 18, 19, 21, 22, 23, 24, 25,
        27, 28, 29, 31, 32, 34, 35, 37, 39, 40, 42, 44, 46, 48,
        50, 53, 55, 58, 60, 63, 66, 69, 73, 76, 80, 85, 90, 95,
        101, 108, 117, 127, 141, 159, 191, 255, 255,
    };
    unsigned wet = balance < 64 ? attenuation[64 - balance] + 16u : 16u;
    codes[0] = balance > 64 ? attenuation[balance - 64] : 0;
    codes[1] = wet > 255 ? 255 : wet;
}

int fmpm_delay_input_filters(float filter[2][3], unsigned hp, unsigned lp)
{
    if (hp > 52 || lp < 34 || lp > 60)
        return -1;
    static const uint32_t hp_round[] = {0xa0451048, 0x00190048};
    lp -= 34;
    unsigned hp_gain = (8192 + highpass_pole[hp]) / 2 + ((hp_round[hp / 32] >> (hp % 32)) & 1u);
    unsigned lp_gain = (16384 - lowpass_pole[lp]) / 2 + ((UINT32_C(0x820080) >> lp) & 1u);
    filter[0][0] = -(float)hp_gain * 0x1p-13f;
    filter[0][1] = hp_gain * 0x1p-13f;
    filter[0][2] = highpass_pole[hp] * 0x1p-13f;
    filter[1][0] = lp_gain * 0x1p-14f;
    filter[1][1] = filter[1][0];
    filter[1][2] = lowpass_pole[lp] * 0x1p-14f;
    return 0;
}

int fmpm_delay_lr_parameters(struct fmpm_delay_lr_config *config, const uint8_t *variation,
                              const float dry[2], const float wet[2])
{
    const int lcr = variation[0] == FMPM_DELAY_LCR;
    unsigned hp = variation[33], lp = variation[34];
    unsigned damping = variation[lcr ? 15 : 13];
    if ((!lcr && variation[0] != FMPM_DELAY_LR) || variation[1] != 0 ||
        damping < 1 || damping > 10 ||
        variation[11] < 1 || variation[11] > 127 || (lcr && variation[13] > 127))
        return -1;

    unsigned tap[4];
    for (unsigned i = 0; i < 4; ++i) {
        unsigned time = 128u * variation[2 + 2 * i] + variation[3 + 2 * i];
        if (time < 1 || time > 7150)
            return -1;
        tap[i] = time * 1129u / 256u;
    }
    *config = (struct fmpm_delay_lr_config){
        .feedback_age = {tap[lcr ? 3 : 2] + 9, tap[lcr ? 1 : 3] + (lcr ? 14 : 9)},
        .output_age = {tap[0] + 14, tap[lcr ? 2 : 1] + 14},
        .input_right = 1.0f,
        .direct = {{dry[0], 0}, {0, dry[1]}},
        .taps = {{0, wet[0], 0}, {0, 0, wet[1]}},
    };
    if (fmpm_delay_input_filters(config->input_filter[0], hp, lp))
        return -1;
    memcpy(config->input_filter[1], config->input_filter[0], sizeof config->input_filter[0]);

    /* The ten H8 damping steps are floor(8192 * (code + 8) / 9). */
    static const int16_t damping_step[] = {8192, 9102, 10012, 10922, 11832,
                                          12743, 13653, 14563, 15473, 16384};
    int current = damping_step[damping - 1];
    int previous = 16384 - current;
    int feedback = ((int)variation[11] - 64) * (lcr ? 500 : 250);
    if (lcr) {
        const unsigned level = variation[13];
        const unsigned squared = level * level;
        /* The native scale is 2.031558. This ratio gives the same integer
         * coefficient at all 128 center levels. */
        const unsigned center = 2u * squared + ((33091u * squared) >> 20);
        config->feedback_filter[0][0] = previous * 0x1p-14f;
        config->feedback_filter[0][1] = current * 0x1p-14f;
        config->feedback_gain[0] = feedback * 0x1p-15f;
        config->taps[0][1] = wet[0] * (32767 * 0x1p-15f);
        config->taps[0][2] = wet[0] * (center * 0x1p-15f);
        config->taps[1][0] = wet[1] * (32767 * 0x1p-15f);
        config->taps[1][2] = wet[1] * (center * 0x1p-15f);
    } else {
        for (unsigned channel = 0; channel < 2; ++channel) {
            config->feedback_filter[channel][0] = ((previous * feedback) >> 15) * 0x1p-14f;
            config->feedback_filter[channel][1] = ((current * feedback) >> 15) * 0x1p-14f;
            config->feedback_gain[channel] = 1.0f;
        }
    }
    return 0;
}

int fmpm_delay_stereo_parameters(struct fmpm_delay_stereo_config *config, const uint8_t *variation,
                                  const float dry[2], const float wet[2])
{
    const int echo = variation[0] == FMPM_DELAY_ECHO;
    unsigned damp = variation[11], left_feedback = variation[echo ? 5 : 7];
    unsigned right_feedback = echo ? variation[9] : left_feedback;
    unsigned secondary = echo ? variation[17] : 0;
    if ((!echo && variation[0] != FMPM_DELAY_CROSS) || variation[1] ||
        damp < 1 || damp > 10 || left_feedback < 1 || left_feedback > 127 ||
        right_feedback < 1 || right_feedback > 127 || secondary > 127)
        return -1;

    unsigned offsets[] = {2, echo ? 6u : 4u, 12, 14};
    unsigned tap[4] = {0};
    for (unsigned i = 0; i < (echo ? 4u : 2u); ++i) {
        unsigned time = 128u * variation[offsets[i]] + variation[offsets[i] + 1];
        if (time < 1 || time > 3550)
            return -1;
        /* Same integer as floor(4.41 * time) over the legal 3550 steps. */
        tap[i] = (time * 4u) + ((time * 214959u) >> 19);
    }
    *config = (struct fmpm_delay_stereo_config){
        .read_offset = {tap[0] + (echo ? 0 : 16384), tap[1] + (echo ? 16384 : 0), tap[2], echo ? tap[3] + 16384 : 0},
        .write_offset = {echo ? 1 : 16384, echo ? 16384 : 1},
        .right_input = {!echo && variation[9] != 0, echo},
    };
    if (fmpm_delay_input_filters(config->input_filter[0], variation[33], variation[34]))
        return -1;
    memcpy(config->input_filter[1], config->input_filter[0], sizeof config->input_filter[0]);
    static const uint16_t damping_q9[] = {256, 228, 199, 171, 142, 114, 85, 57, 28, 0};
    float damping = damping_q9[damp - 1] * 0x1p-9f;
    config->feedback[0][!echo] = ((((int)left_feedback - 64) * 500) >> 6) * 0x1p-9f;
    config->feedback[1][echo] = ((((int)right_feedback - 64) * 500) >> 6) * 0x1p-9f;
    const float second = ((4161u * secondary * secondary) >> 17) * 0x1p-9f;
    for (unsigned side = 0; side < 2; ++side) {
        config->damping[side][0] = damping;
        config->damping[side][1] = 1.0f - damping;
        config->direct[side][side] = echo ? 0.0f : dry[side];
        config->taps[side][0] = echo ? 1.0f : 0.5f * wet[side];
        config->taps[side][side + 1] = second;
    }
    return 0;
}

int fmpm_delay_lr_reset_split(struct fmpm_delay_lr *delay, const struct fmpm_delay_lr_config *config,
                              float *ram, unsigned capacity, float *tail, unsigned tail_capacity)
{
    unsigned length = 0;
    for (unsigned channel = 0; channel < 2; ++channel) {
        unsigned feedback = config->feedback_age[channel], output = config->output_age[channel];
        if (feedback < 4 || output < 4)
            return -1;
        if (feedback > length)
            length = feedback;
        if (output > length)
            length = output;
    }
    if (!ram || (length > capacity && (!tail || length - capacity > tail_capacity)))
        return -1;
    // Samples older than elapsed are masked until written by this preset.
    if (config != &delay->config)
        memcpy(&delay->config, config, sizeof(*config));
    delay->ram = ram;
    delay->ram_tail = tail;
    delay->length = length;
    delay->split = length < capacity ? length : capacity;
    delay->head = 0;
    delay->elapsed = 0;
    memset(delay->filter_history, 0, sizeof(delay->filter_history));
    memset(delay->previous_feedback, 0, sizeof(delay->previous_feedback));
    return 0;
}

int fmpm_delay_lr_reset(struct fmpm_delay_lr *delay, const struct fmpm_delay_lr_config *config,
                        float *ram, unsigned capacity)
{
    return fmpm_delay_lr_reset_split(delay, config, ram, capacity, 0, 0);
}

static inline float *delay_cell(const struct fmpm_delay_lr *delay, unsigned index)
{
    if (index < delay->split)
        return &delay->ram[index];
    return &delay->ram_tail[index - delay->split];
}

static inline float read_delay(const struct fmpm_delay_lr *delay, unsigned age)
{
    if (age > delay->elapsed)
        return 0;
    unsigned index = delay->head - age;
    if (delay->head < age)
        index += delay->length;
    return *delay_cell(delay, index);
}

void fmpm_delay_lr_process(struct fmpm_delay_lr *delay, unsigned frames, float *stereo)
{
    const struct fmpm_delay_lr_config *config = &delay->config;
    for (unsigned frame = 0; frame < frames; ++frame) {
        float left = fmpm_effect_filter(config->input_filter[0], delay->filter_history[0], stereo[2 * frame]);
        float right = fmpm_effect_filter(config->input_filter[1], delay->filter_history[1], stereo[2 * frame + 1]);
        float recent_left = read_delay(delay, config->feedback_age[0]);
        float recent_right = read_delay(delay, config->feedback_age[1]);
        float tap_left = read_delay(delay, config->output_age[0]);
        float tap_right = read_delay(delay, config->output_age[1]);

        float feedback_left = delay->previous_feedback[0] * config->feedback_filter[0][0] +
                              recent_left * config->feedback_filter[0][1];
        float feedback_right = delay->previous_feedback[1] * config->feedback_filter[1][0] +
                               recent_right * config->feedback_filter[1][1];
        delay->previous_feedback[0] = recent_left;
        delay->previous_feedback[1] = recent_right;
        *delay_cell(delay, delay->head) = ((left + right * config->input_right) +
                                          feedback_left * config->feedback_gain[0]) +
                                          feedback_right * config->feedback_gain[1];
        if (++delay->head == delay->length)
            delay->head = 0;
        if (delay->elapsed < delay->length)
            ++delay->elapsed;

        float echo_left = (recent_left * config->taps[0][0] + tap_left * config->taps[0][1]) +
                          tap_right * config->taps[0][2];
        float echo_right = (recent_right * config->taps[1][0] + tap_right * config->taps[1][2]) +
                           tap_left * config->taps[1][1];
        float direct_left = left * config->direct[0][0] + right * config->direct[0][1];
        float direct_right = right * config->direct[1][1] + left * config->direct[1][0];
        stereo[2 * frame] = echo_left + direct_left;
        stereo[2 * frame + 1] = echo_right + direct_right;
    }
}

/* Scalar playback of the recovered native Delay L/R tap schedule. */
#include "delay_lr.h"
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

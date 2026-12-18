/* Insert filters recovered from the Yamaha software engine and VL70-m ROM. */
#include "insert.h"

#ifdef FMPM_INSERT_REFERENCE
typedef double insert_real;
#else
typedef float insert_real;
#endif

static insert_real saturate(insert_real sample)
{
    if (sample > 131071)
        return 131071;
    if (sample < -131072)
        return -131072;
    return sample;
}

static inline insert_real coefficient(const float *bank, unsigned slot)
{
    return bank[slot - FMPM_INSERT_FIRST_COEFFICIENT];
}

static float shape_drive(const float *bank, float input)
{
    static const unsigned stage_gain[] = {0x83, 0x87, 0x8a, 0x8d, 0x90};
    insert_real clipped = saturate(coefficient(bank, 0x76) * input);
    float sum = (float)(clipped * coefficient(bank, 0x91));
    for (unsigned i = 0; i < 4; ++i) {
        clipped = saturate(clipped * coefficient(bank, stage_gain[i]));
        sum = (float)(clipped * coefficient(bank, 0x92 + i) + sum);
    }
    clipped = saturate(clipped * coefficient(bank, stage_gain[4]));
    return (float)((clipped * coefficient(bank, 0x96) + sum) * coefficient(bank, 0xa1));
}

void fmpm_insert_process(struct fmpm_insert *insert, const float bank[FMPM_INSERT_COEFFICIENTS],
                         bool nonlinear, unsigned frames, float *stereo)
{
    /* These stores retain the original rounding points even if the build
     * evaluates the filter and drive sums with wider intermediates. */
    float *h = insert->history;
    for (unsigned frame = 0; frame < frames; ++frame) {
        float left = stereo[2 * frame];
        float right = stereo[2 * frame + 1];
        float dry_left = (float)(coefficient(bank, 0xad) * left);
        float dry_right = (float)(coefficient(bank, 0xb1) * right);
        float input = (float)(coefficient(bank, 0x6d) * left + coefficient(bank, 0x6e) * right);
        insert_real high = (coefficient(bank, 0x71) * h[1] + coefficient(bank, 0x70) * input) +
                           coefficient(bank, 0x6f) * h[0];
        insert_real low = (coefficient(bank, 0x74) * h[2] + coefficient(bank, 0x72) * h[1]) +
                          coefficient(bank, 0x73) * high;
        h[0] = input;
        h[1] = (float)high;
        h[2] = (float)low;

        float drive = (float)low;
        if (nonlinear)
            drive = shape_drive(bank, drive);

        insert_real first = (coefficient(bank, 0xa3) * drive + coefficient(bank, 0xa2) * h[3]) +
                            coefficient(bank, 0xa4) * h[4];
        insert_real middle = (((coefficient(bank, 0xa9) * first + coefficient(bank, 0xa8) * h[4]) +
                               coefficient(bank, 0xa7) * h[5]) + coefficient(bank, 0xa6) * h[6]) +
                             coefficient(bank, 0xa5) * h[7];
        insert_real last = (coefficient(bank, 0xac) * h[8] + coefficient(bank, 0xab) * middle) +
                           coefficient(bank, 0xaa) * h[6];
        h[3] = drive;
        h[5] = h[4];
        h[7] = h[6];
        h[4] = (float)first;
        h[6] = (float)middle;
        h[8] = (float)last;
        stereo[2 * frame] = (float)(coefficient(bank, 0xb0) * h[8] + dry_left);
        stereo[2 * frame + 1] = (float)(coefficient(bank, 0xb3) * h[8] + dry_right);
    }
}

static float native_coefficient(uint16_t word, float scale)
{
    int32_t value = word;
    if (value > INT16_MAX)
        value -= UINT16_MAX + 1;
    return (float)value * scale;
}

static void init_eq(struct fmpm_insert_eq *eq, const uint16_t *words,
                    const uint8_t *slots, float shelf_scale)
{
    const float q14 = 1.0f / 16384.0f;
    *eq = (struct fmpm_insert_eq){0};
    for (unsigned i = 0; i < 3; ++i) {
        eq->low[i] = native_coefficient(words[slots[i]], q14);
        eq->high[i] = native_coefficient(words[slots[8 + i]], shelf_scale);
    }
    for (unsigned i = 0; i < 5; ++i)
        eq->mid[i] = native_coefficient(words[slots[3 + i]], q14);
}

void fmpm_insert_eq_init(struct fmpm_insert_eq *eq, const uint16_t words[FMPM_NATIVE_INSERT_WORDS])
{
    static const uint8_t slots[] = {6, 5, 3, 12, 11, 10, 9, 8, 18, 17, 15};
    init_eq(eq, words, slots, 1.0f / 2048.0f);
}

void fmpm_chorus_eq_init(struct fmpm_insert_eq *eq, const uint16_t words[FMPM_NATIVE_CHORUS_WORDS])
{
    static const uint8_t slots[] = {0x0e, 0x0d, 0x0c, 0x15, 0x14, 0x13, 0x12, 0x11, 0x1e, 0x1d, 0x1c};
    init_eq(eq, words, slots, 1.0f / 8192.0f);
}

static inline float low_mid_sample(const float low[3], const float mid[5], float delay[3], float sample)
{
    float shelf = low[0] * sample + delay[0];
    delay[0] = low[1] * sample + low[2] * shelf;
    float band = mid[0] * shelf + delay[1];
    delay[1] = mid[1] * shelf + mid[3] * band + delay[2];
    delay[2] = mid[2] * shelf + mid[4] * band;
    return band;
}

static inline float eq_sample(struct fmpm_insert_eq *eq, float sample)
{
    /* Transposed direct form. Feedback words already carry the MEG sign. */
    float *delay = eq->delay;
    float mid = low_mid_sample(eq->low, eq->mid, delay, sample);
    float high = eq->high[0] * mid + delay[3];
    delay[3] = eq->high[1] * mid + eq->high[2] * high;
    return high;
}

void fmpm_insert_eq_process(struct fmpm_insert_eq *eq, unsigned frames, float *mono)
{
    for (unsigned frame = 0; frame < frames; ++frame)
        mono[frame] = eq_sample(eq, mono[frame]);
}

void fmpm_insert_eq_process_stereo(struct fmpm_insert_eq eq[2], unsigned frames, float *stereo)
{
    for (unsigned frame = 0; frame < frames; ++frame) {
        stereo[2 * frame] = eq_sample(&eq[0], stereo[2 * frame]);
        stereo[2 * frame + 1] = eq_sample(&eq[1], stereo[2 * frame + 1]);
    }
}

void fmpm_insert_drive_filter_init(struct fmpm_insert_drive_filter *filter,
                                    const uint16_t words[FMPM_NATIVE_INSERT_WORDS])
{
    const float q14 = 1.0f / 16384.0f, q11 = 1.0f / 2048.0f;
    static const uint8_t low_slots[3] = {6, 5, 3};
    static const uint8_t lowpass_slots[5] = {16, 17, 18, 15, 14};
    *filter = (struct fmpm_insert_drive_filter){0};
    for (unsigned i = 0; i < 3; ++i)
        filter->low[i] = native_coefficient(words[low_slots[i]], q14);
    for (unsigned i = 0; i < 5; ++i) {
        filter->mid[i] = native_coefficient(words[12 - i], q14);
        filter->lowpass[i] = native_coefficient(words[lowpass_slots[i]], q11);
    }
}

static inline float drive_filter_sample(struct fmpm_insert_drive_filter *filter, float input)
{
    float *delay = filter->delay;
    const float *lowpass = filter->lowpass;
    float mid = low_mid_sample(filter->low, filter->mid, delay, input);
    float output = lowpass[0] * mid + delay[3];
    delay[3] = lowpass[1] * mid + lowpass[3] * output + delay[4];
    delay[4] = lowpass[2] * mid + lowpass[4] * output;
    return output;
}

void fmpm_insert_drive_filter_process(struct fmpm_insert_drive_filter *filter,
                                       unsigned frames, float *mono)
{
    for (unsigned frame = 0; frame < frames; ++frame)
        mono[frame] = drive_filter_sample(filter, mono[frame]);
}

/* Both preset loaders use this compensation. Keep one cold copy in flash. */
static __attribute__((noinline)) void set_native_shape_gains(float *output, const uint16_t *words)
{
    output[0x76 - FMPM_INSERT_FIRST_COEFFICIENT] = (float)words[1] * (1.0f / 512.0f);
    output[0x83 - FMPM_INSERT_FIRST_COEFFICIENT] = (float)words[7] * (1.0f / 512.0f);
    /* match the output-level word's linear gain at small signal even
     * though the software shaper uses extra weighted clipping stages */
    float gain = shape_drive(output, 1.0f);
    float native_slope = (float)words[1] * (float)words[7] * (1.0f / 262144.0f);
    output[0xa1 - FMPM_INSERT_FIRST_COEFFICIENT] *= ((float)words[0] * (1.0f / 32768.0f)) * native_slope / gain;
}

void fmpm_insert_drive_init(struct fmpm_insert_drive *drive,
                            const uint16_t words[FMPM_NATIVE_INSERT_WORDS],
                            const float shape[FMPM_INSERT_COEFFICIENTS], float dry, float wet)
{
    fmpm_insert_drive_filter_init(&drive->filter, words);
    for (unsigned index = 0; index < FMPM_INSERT_COEFFICIENTS; ++index)
        drive->shape[index] = shape[index];
    set_native_shape_gains(drive->shape, words);
    drive->dry = dry;
    drive->wet = wet;
    drive->use_meg = false;
}

/* Fold the five tap weights and measured AD1-to-wet normalization into
 * the level word. The insert or system mixer applies the saved wet gain. */
static inline float meg_wet_gain(uint16_t level)
{
    return level * (6553.0f / 32768.0f) * (0x1.6a09e6p+3f / 32768.0f);
}

void fmpm_meg_drive_parameters(unsigned drive, unsigned output, uint16_t *drive_word, uint16_t *output_word)
{
    /* MU2000 gain words shared by Overdrive, Distortion and Amp Simulator.
     * Below drive 10 the output compensation depends on drive. */
    static const uint32_t low_drive_gain_q18[] = {
        94149, 51058, 31974, 21852, 15901, 12072, 9486, 7641, 6296, 5274,
    };
    unsigned squared = output * output;
    unsigned level = drive < 10 ? (squared * low_drive_gain_q18[drive]) >> 18 :
                                   (squared * 35811u) >> 21;
    *drive_word = 704u + 252u * drive + ((7612u * drive) >> 14);
    *output_word = output && !level ? 1 : level;
}

void fmpm_insert_drive_init_meg(struct fmpm_insert_drive *drive,
                               const uint16_t words[FMPM_NATIVE_INSERT_WORDS],
                               const struct fmpm_meg_drive_config *config, float dry, float wet)
{
    fmpm_insert_drive_filter_init(&drive->filter, words);
    drive->meg.drive_gain = config->drive_gain * (1.0f / 2048.0f);
    drive->meg.output_gain = meg_wet_gain(config->output_gain);
    drive->meg.highpass_gain = (config->distortion ? 16361 : 16326) * (0.5f / 16384.0f);
    drive->meg.highpass_feedback = (config->distortion ? 16337 : 16268) * (1.0f / 16384.0f);
    drive->meg.prefilter_gain = (config->distortion ? 7593 : 3085) * (1448.0f / (16384.0f * 2048.0f));
    drive->meg.prefilter_feedback = (config->distortion ? 1198 : 10214) * (1.0f / 16384.0f);
    drive->meg.input = 0.0f;
    drive->meg.highpass = 0.0f;
    drive->meg.prefilter = 0.0f;
    drive->dry = dry;
    drive->wet = wet;
    drive->use_meg = true;
}

static inline float meg_clip(float input)
{
    if (input > 1.0f)
        return 1.0f;
    if (input < -1.0f)
        return -1.0f;
    return input;
}

static inline float meg_clip_ladder(float input, float gain, float third, float tail)
{
    float tap = meg_clip(4.0f * input);
    tap = meg_clip(tap * gain);
    tap = meg_clip(tap * gain);
    tap = meg_clip(tap * third);
    float sum = tap;
    for (unsigned i = 0; i < 4; ++i) {
        tap = meg_clip(tap * tail);
        sum += tap;
    }
    return sum;
}

static float meg_drive_sample(struct fmpm_insert_drive *drive, float input)
{
    float high = (input - drive->meg.input) * drive->meg.highpass_gain +
                 drive->meg.highpass * drive->meg.highpass_feedback;
    float last = drive->meg.prefilter;
    drive->meg.prefilter = (high + drive->meg.highpass) * drive->meg.prefilter_gain +
                           last * drive->meg.prefilter_feedback;
    drive->meg.input = input;
    drive->meg.highpass = high;
    float sum = meg_clip_ladder(last, drive->meg.drive_gain, 29373.0f / 2048.0f, 2160.0f / 2048.0f);
    return sum * drive->meg.output_gain;
}

void fmpm_insert_drive_process(struct fmpm_insert_drive *drive, unsigned frames, float *mono)
{
    if (drive->use_meg) {
        for (unsigned frame = 0; frame < frames; ++frame) {
            float input = mono[frame];
            /* The MEG mixes the previous frame's dry input with this wet output. */
            float dry_input = drive->meg.input;
            float shaped = meg_drive_sample(drive, input);
            mono[frame] = dry_input * drive->dry + drive_filter_sample(&drive->filter, shaped) * drive->wet;
        }
        return;
    }
    for (unsigned frame = 0; frame < frames; ++frame) {
        float input = mono[frame];
        float shaped = shape_drive(drive->shape, input * 32768.0f) * (1.0f / 32768.0f);
        mono[frame] = input * drive->dry + drive_filter_sample(&drive->filter, shaped) * drive->wet;
    }
}

static inline float meg_amp_write(float sample)
{
    return (int32_t)(sample * 0x1p23f) * 0x1p-23f;
}

static inline float amp_biquad(const float coefficients[5], float state[2], float input, bool precise)
{
    float output = coefficients[0] * input + state[0];
    if (precise)
        output = meg_amp_write(output);
    state[0] = coefficients[1] * input + coefficients[3] * output + state[1];
    state[1] = coefficients[2] * input + coefficients[4] * output;
    return output;
}

static inline float amp_shelf(struct fmpm_amp_filters *filters, float input, bool precise)
{
    float output = filters->shelf[0] * input + filters->state[6];
    if (precise)
        output = meg_amp_write(output);
    filters->state[6] = filters->shelf[1] * input + filters->shelf[2] * output;
    return output;
}

static inline float amp_output(struct fmpm_amp_filters *filters, float input, bool precise)
{
    float cutoff = amp_biquad(filters->cutoff, filters->state + 2, input, precise);
    /* The MEG writes each stage to a 24-bit register, so the shelf and
     * cabinet must follow the captured order when those writes are modeled. */
    if (precise)
        cutoff = amp_shelf(filters, cutoff, true);
    float cabinet = amp_biquad(filters->cabinet, filters->state + 4, cutoff, precise);
    return precise ? cabinet : amp_shelf(filters, cabinet, false);
}

void fmpm_amp_filters_init(struct fmpm_amp_filters *filters,
                           const uint16_t input[FMPM_AMP_INPUT_WORDS],
                           const uint16_t words[FMPM_NATIVE_INSERT_WORDS])
{
    static const uint8_t input_slots[] = {4, 3, 2, 1, 0};
    static const uint8_t cutoff_slots[] = {10, 11, 12, 9, 8};
    static const uint8_t cabinet_slots[] = {18, 17, 16, 15, 14};
    static const uint8_t shelf_slots[] = {6, 5, 3};
    const float q14 = 1.0f / 16384.0f, q11 = 1.0f / 2048.0f;
    *filters = (struct fmpm_amp_filters){0};
    for (unsigned i = 0; i < 5; ++i) {
        filters->input[i] = native_coefficient(input[input_slots[i]], q14);
        filters->cutoff[i] = native_coefficient(words[cutoff_slots[i]], q14);
        filters->cabinet[i] = native_coefficient(words[cabinet_slots[i]], q11);
    }
    for (unsigned i = 0; i < 3; ++i)
        filters->shelf[i] = native_coefficient(words[shelf_slots[i]], q14);
}

void fmpm_amp_filters_process(struct fmpm_amp_filters *filters, unsigned frames, float *mono)
{
    for (unsigned frame = 0; frame < frames; ++frame)
        mono[frame] = amp_output(filters, amp_biquad(filters->input, filters->state, mono[frame], false), false);
}

void fmpm_amp_init(struct fmpm_amp *amp, const uint16_t input[FMPM_AMP_INPUT_WORDS],
                   const uint16_t words[FMPM_NATIVE_INSERT_WORDS],
                   const float shape[FMPM_AMP_SHAPE_COEFFICIENTS], float dry, float wet)
{
    /* The archived amp only needs the stage multipliers, tap weights and
     * output trim. Drive and compensation supply the other shaper words. */
    static const uint8_t slots[FMPM_AMP_SHAPE_COEFFICIENTS] = {
        0x87, 0x8a, 0x8d, 0x90, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0xa1,
    };
    fmpm_amp_filters_init(&amp->filters, input, words);
    for (unsigned i = 0; i < FMPM_AMP_SHAPE_COEFFICIENTS; ++i)
        amp->shape[slots[i] - FMPM_INSERT_FIRST_COEFFICIENT] = shape[i];
    set_native_shape_gains(amp->shape, words);
    amp->dry = dry;
    amp->wet = wet;
    amp->use_meg = false;
}

void fmpm_amp_init_meg(struct fmpm_amp *amp, const uint16_t input[FMPM_AMP_INPUT_WORDS],
                       const uint16_t words[FMPM_NATIVE_INSERT_WORDS],
                       const struct fmpm_meg_amp_config *config, float dry, float wet)
{
    fmpm_amp_filters_init(&amp->filters, input, words);
    const float half = 0.5f / 16384.0f;
    const float pre_gain = 1448.0f / (2048.0f * 16384.0f);
    amp->meg = (struct fmpm_meg_amp){
        .drive_gain = config->drive_gain * (1.0f / 2048.0f),
        .output_gain = meg_wet_gain(config->output_gain),
        .highpass_gain = (config->tube ? 15930 : 16384) * half,
        .highpass_zero = config->tube ? -15930.0f * half : 0.0f,
        .highpass_feedback = config->tube ? 15476.0f / 16384.0f : 0.0f,
        .prefilter_gain = (config->tube ? 2236 : 16384) * pre_gain,
        .prefilter_zero = config->tube ? 2235.0f * pre_gain : 0.0f,
        .prefilter_feedback = config->tube ? 11913.0f / 16384.0f : 0.0f,
    };
    amp->dry = dry;
    amp->wet = wet;
    amp->precise = config->precise;
    if (config->precise) {
        /* Normalize after the last MEG write so every filter works at the
         * register's original signal level. */
        amp->meg.output_gain = config->output_gain * (6553.0f / 32768.0f) * (1.0f / 32768.0f);
        /* The measured wet return uses four times the Q15 word 23038.
         * Fold in DSP output normalization and the insert's half-wet scale. */
        amp->wet *= 16.0f * (23038.0f / 32768.0f);
    }
    amp->use_meg = true;
}

static inline float meg_amp_gate(struct fmpm_meg_amp *meg, float input)
{
    /* MEG 0x135–0x141 tracks the peak and release. The two rectifiers
     * at 0x16d and 0x16f produce the knees at 7/8 and full gate gain. */
    float level = 8.0f * (input < 0.0f ? -input : input);
    if (level > 1.0f)
        level = 1.0f;
    const float release = 32757.0f / 32768.0f;
    float peak = meg->gate_peak * release;
    meg->gate_peak = peak > level ? (int32_t)(peak * 0x1p23f) * 0x1p-23f : level;
    float envelope = meg->gate_envelope * release + meg->gate_peak * (1.0f - release);
    int32_t envelope_word = (int32_t)((envelope > level ? envelope : level) * 0x1p23f);
    meg->gate_envelope = envelope_word * 0x1p-23f;
    /* Keep the detector's 24-bit writes and negative divide-by-eight
     * rounding, which are significant near the opening threshold. */
    float target = ((envelope_word + 7) >> 3) * 0x1p-11f;
    if (target < 0.875f)
        target = 2.0f * target - 0.875f;
    if (target < 0.0f)
        target = 0.0f;
    else if (target > 1.0f)
        target = 1.0f;

    /* The two delayed feed coefficients in 0x138–0x13a have unit
     * steady-state gain after folding in the MEG's 1/64 target scale. */
    float feed = meg->gate_target * (23520.0f / (64.0f * 32768.0f));
    float gain = feed + meg->gate_delay;
    meg->gate_delay = feed + gain * (32033.0f / 32768.0f);
    meg->gate_target = target;
    return gain;
}

void fmpm_amp_process(struct fmpm_amp *amp, unsigned frames, float *mono)
{
    if (amp->use_meg) {
        struct fmpm_meg_amp *meg = &amp->meg;
        bool precise = amp->precise;
        for (unsigned frame = 0; frame < frames; ++frame) {
            float input = mono[frame];
            float high = input * meg->highpass_gain + meg->highpass_delay;
            if (precise)
                high = meg_amp_write(high);
            meg->highpass_delay = input * meg->highpass_zero + high * meg->highpass_feedback;
            float gated = high * meg_amp_gate(meg, high);
            float prefiltered = gated * meg->prefilter_gain + meg->prefilter_delay;
            if (precise)
                prefiltered = meg_amp_write(prefiltered);
            meg->prefilter_delay = gated * meg->prefilter_zero + prefiltered * meg->prefilter_feedback;
            float sum = meg_clip_ladder(meg->prefiltered, meg->drive_gain, 25933.0f / 2048.0f, 2288.0f / 2048.0f);
            float wet = sum * meg->output_gain;
            if (precise)
                wet = meg_amp_write(wet);
            float shaped = amp_output(&amp->filters, wet, precise);
            mono[frame] = meg->dry_input * amp->dry + shaped * amp->wet;
            meg->dry_input = input;
            meg->prefiltered = prefiltered;
        }
        return;
    }
    for (unsigned frame = 0; frame < frames; ++frame) {
        float input = mono[frame];
        float filtered = amp_biquad(amp->filters.input, amp->filters.state, input, false);
        float shaped = shape_drive(amp->shape, filtered * 32768.0f) * (1.0f / 32768.0f);
        mono[frame] = input * amp->dry + amp_output(&amp->filters, shaped, false) * amp->wet;
    }
}

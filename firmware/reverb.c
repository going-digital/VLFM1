/* Sample-domain model of the recovered six-allpass reverb. */
#include "reverb.h"
#include "memory.h"

static const uint8_t allpass_read[] = {0, 11, 1, 16, 6, 17};
static const uint8_t allpass_write[] = {7, 15, 9, 20, 13, 22};
static const uint8_t feedback_read[] = {29, 31, 38, 39, 40, 41};
static const uint8_t feedback_write[] = {36, 37, 44, 45, 46, 47};
static const uint8_t early_taps[2][4] = {{2, 3, 4, 5}, {12, 14, 18, 19}};
static const uint8_t late_taps[2][6] = {{21, 23, 24, 25, 26, 28}, {32, 33, 34, 35, 42, 43}};
enum { INPUT_WRITE = 27, INPUT_READ = 8 };

#ifdef FMPM_REVERB_PACKED
enum { REVERB_WRITE = UINT16_MAX, REVERB_UNUSED = UINT16_MAX - 1, REVERB_SPAN = 32 };
struct reverb_delay_layout {
    uint16_t length[48];
    uint8_t writer[48];
};

static int assign_tap(struct fmpm_reverb *reverb, unsigned read,
                      const uint8_t *writes, unsigned count, unsigned preceding,
                      struct reverb_delay_layout *layout)
{
    // Find the youngest available source and use the last write to break ties.
    const unsigned reference_size = 32768;
    unsigned age = reference_size;
    unsigned writer = 0;
    for (unsigned i = 0; i < count; ++i) {
        unsigned delta = (reverb->offset[read] - (unsigned)reverb->offset[writes[i]]) &
                         (reference_size - 1);
        if (!delta && i >= preceding)
            delta = reference_size;
        if (delta <= age) {
            age = delta;
            writer = i;
        }
    }
    // A line that has already written in this frame has advanced its head.
    unsigned distance = age + (writer < preceding);
    if (distance > FMPM_REVERB_SAMPLES)
        return -1;
    unsigned slot = writes[writer];
    reverb->ports[read].age = (uint16_t)age;
    reverb->active_ports[reverb->active_port_count++] = (uint8_t)read;
    layout->writer[read] = (uint8_t)slot;
    if (distance > layout->length[slot])
        layout->length[slot] = (uint16_t)distance;
    return 0;
}

static int prepare_packed_delays(struct fmpm_reverb *reverb, unsigned capacity)
{
    uint8_t writes[1 + sizeof(allpass_write) + sizeof(feedback_write)];
    unsigned count = 0;
    writes[count++] = INPUT_WRITE;
    for (unsigned stage = 0; stage < 2; ++stage)
        writes[count++] = allpass_write[stage];
    for (unsigned line = 0; line < reverb->feedback_lines; ++line)
        writes[count++] = feedback_write[line];
    unsigned pickup_preceding = count;
    for (unsigned stage = 2; stage < 6; ++stage)
        writes[count++] = allpass_write[stage];

    struct reverb_delay_layout layout;
    reverb->active_port_count = 0;
    for (unsigned port = 0; port < 48; ++port)
        reverb->ports[port].age = REVERB_UNUSED;
    memset(&layout, 0, sizeof(layout));
    int failed = assign_tap(reverb, INPUT_READ, writes, count, 1, &layout);
    for (unsigned stage = 0; stage < 6; ++stage) {
        unsigned preceding = stage < 2 ? 1 + stage : pickup_preceding + stage - 2;
        if (reverb->allpass_mask & (1u << stage))
            failed |= assign_tap(reverb, allpass_read[stage], writes, count, preceding, &layout);
    }
    for (unsigned line = 0; line < reverb->feedback_lines; ++line)
        failed |= assign_tap(reverb, feedback_read[line], writes, count, 3 + line, &layout);
    for (unsigned channel = 0; channel < 2; ++channel) {
        for (unsigned i = 0; i < 4; ++i)
            failed |= assign_tap(reverb, early_taps[channel][i], writes, count, pickup_preceding, &layout);
        for (unsigned i = 0; i < 6; ++i)
            failed |= assign_tap(reverb, late_taps[channel][i], writes, count, pickup_preceding, &layout);
    }
    unsigned length = 0;
    for (unsigned i = 0; i < count; ++i) {
        unsigned slot = writes[i];
        unsigned end = length + layout.length[slot];
        if (end > capacity)
            return -1;
        reverb->ports[slot].start = reverb->ports[slot].head = (uint16_t)length;
        reverb->ports[slot].end = (uint16_t)end;
        if (end != length) {
            reverb->ports[slot].age = REVERB_WRITE;
            reverb->active_ports[reverb->active_port_count++] = (uint8_t)slot;
        }
        length = end;
    }
    if (failed)
        return -1;
    // Each read visits its writer's first sample at age t, then advances by
    // one per frame. A private cursor avoids looking up the writer at runtime.
    for (unsigned i = 0; i < reverb->active_port_count; ++i) {
        unsigned read = reverb->active_ports[i];
        if (reverb->ports[read].age == REVERB_WRITE)
            continue;
        unsigned writer = layout.writer[read];
        reverb->ports[read].start = reverb->ports[read].head = reverb->ports[writer].start;
        reverb->ports[read].end = reverb->ports[writer].end;
    }
    return (int)length;
}
#elif !defined(FMPM_REVERB_WIDE_RING)
static uint16_t first_write_age(const struct fmpm_reverb *reverb, unsigned read,
                                const uint8_t *writes, unsigned count, unsigned preceding)
{
    unsigned earliest = FMPM_REVERB_SAMPLES;
    for (unsigned i = 0; i < count; ++i) {
        // The cursor descends by one per frame. An earlier store reaches this
        // cell once the elapsed time equals the distance between the taps.
        unsigned age = (reverb->offset[read] - (unsigned)reverb->offset[writes[i]]) &
                       (FMPM_REVERB_SAMPLES - 1u);
        if (!age && i >= preceding)
            age = FMPM_REVERB_SAMPLES; // This store has not happened yet in the current frame.
        if (age < earliest)
            earliest = age;
    }
    return (uint16_t)earliest;
}

static void prepare_delay_ages(struct fmpm_reverb *reverb)
{
    uint8_t writes[1 + sizeof(allpass_write) + sizeof(feedback_write)];
    unsigned count = 0;
    writes[count++] = INPUT_WRITE;
    for (unsigned i = 0; i < 2; ++i)
        writes[count++] = allpass_write[i];
    for (unsigned i = 0; i < reverb->feedback_lines; ++i)
        writes[count++] = feedback_write[i];
    unsigned pickup_preceding = count;
    for (unsigned i = 2; i < 6; ++i)
        writes[count++] = allpass_write[i];

    uint16_t *age = reverb->first_write_age;
    age[INPUT_READ] = first_write_age(reverb, INPUT_READ, writes, count, 1);
    for (unsigned i = 0; i < 6; ++i) {
        unsigned preceding = i < 2 ? 1 + i : pickup_preceding + i - 2;
        age[allpass_read[i]] = first_write_age(reverb, allpass_read[i], writes, count, preceding);
    }
    for (unsigned i = 0; i < reverb->feedback_lines; ++i)
        age[feedback_read[i]] = first_write_age(reverb, feedback_read[i], writes, count, 3 + i);
    for (unsigned channel = 0; channel < 2; ++channel) {
        for (unsigned i = 0; i < 4; ++i) {
            unsigned tap = early_taps[channel][i];
            age[tap] = first_write_age(reverb, tap, writes, count, pickup_preceding);
        }
        for (unsigned i = 0; i < 6; ++i) {
            unsigned tap = late_taps[channel][i];
            age[tap] = first_write_age(reverb, tap, writes, count, pickup_preceding);
        }
    }
}
#endif

static uint16_t read16(const uint8_t *bytes)
{
    return (uint16_t)((uint16_t)bytes[1] << 8 | bytes[0]);
}

static fmpm_reverb_real coefficient(const uint8_t *words, unsigned index, unsigned scale)
{
    uint16_t bits = read16(words + 2 * index);
    int word = bits <= INT16_MAX ? bits : (int)bits - 65536;
    return (fmpm_reverb_real)word / (fmpm_reverb_real)scale;
}

#ifdef FMPM_SHARED_EFFECT_HISTORY
#if !defined(FMPM_REVERB_PACKED) || defined(FMPM_REVERB_WIDE_RING)
#error Shared history requires the packed reverb layout
#endif
int fmpm_reverb_reset_shared(struct fmpm_reverb *reverb, const uint8_t record[FMPM_REVERB_RECORD_BYTES],
                            const fmpm_reverb_real return_gain[2], float *ram, unsigned capacity)
#else
int fmpm_reverb_reset(struct fmpm_reverb *reverb, const uint8_t record[FMPM_REVERB_RECORD_BYTES],
                      const fmpm_reverb_real return_gain[2])
#endif
{
    static const uint8_t input_words[] = {0x53, 0x55, 0x54, 0x43, 0x45, 0x44};
    static const uint8_t allpass_words[6][4] = {
        {14, 15, 12, 13}, {30, 31, 28, 29}, {18, 19, 16, 17},
        {40, 41, 38, 39}, {26, 27, 24, 25}, {44, 45, 42, 43},
    };
    static const uint8_t feedback_words[6][4] = {
        {71, 70, 1, 0}, {73, 72, 3, 2}, {87, 86, 5, 4},
        {89, 88, 7, 6}, {91, 90, 9, 8}, {93, 92, 11, 10},
    };
    static const uint8_t early_words[2][4] = {{0x14, 0x15, 0x16, 0x17}, {0x24, 0x25, 0x2e, 0x2f}};

    if (record[0] > 4 || record[1] > 63)
        return -1;
#ifdef FMPM_REVERB_WIDE_RING
    memset(reverb->delay, 0, sizeof(reverb->delay));
#else
    reverb->elapsed = 0;
#endif
    memset(reverb->history, 0, sizeof(reverb->history));
#ifndef FMPM_REVERB_PACKED
    reverb->cursor = 0;
#endif
    reverb->allpass_mask = record[1];
    for (unsigned i = 0; i < 48; ++i)
        reverb->offset[i] = read16(record + 196 + 2 * i);
    reverb->feedback_lines = reverb->offset[46] && reverb->offset[47] ? 6 : 4;
#ifdef FMPM_REVERB_PACKED
    unsigned packed_capacity = FMPM_REVERB_SAMPLES;
#ifdef FMPM_SHARED_EFFECT_HISTORY
    if (!ram)
        return -1;
    if (capacity < packed_capacity)
        packed_capacity = capacity;
#endif
    int packed_samples = prepare_packed_delays(reverb, packed_capacity);
    if (packed_samples < 0)
        return -1;
#elif !defined(FMPM_REVERB_WIDE_RING)
    prepare_delay_ages(reverb);
#endif

    const uint8_t *words = record + 4;
    for (unsigned i = 0; i < 6; ++i)
        reverb->input[i] = coefficient(words, input_words[i], i < 3 ? 8192 : 16384);
    for (unsigned stage = 0; stage < 6; ++stage) {
        for (unsigned i = 0; i < 4; ++i) {
            unsigned scale = stage >= 2 && (i & 1u) == 0 ? 32768 : 16384;
            reverb->allpass[stage][i] = coefficient(words, allpass_words[stage][i], scale);
            reverb->feedback[stage][i] = coefficient(words, feedback_words[stage][i], i == 0 ? 32768 : 16384);
        }
    }
    for (unsigned channel = 0; channel < 2; ++channel) {
        for (unsigned i = 0; i < 4; ++i) {
            reverb->early[channel][i] = coefficient(words, early_words[channel][i], 32768);
            reverb->late[channel][i] = 1;
        }
        reverb->return_gain[channel] = return_gain[channel];
    }
    reverb->late[0][4] = coefficient(words, 0x4d, 16384);
    reverb->late[0][5] = coefficient(words, 0x4e, 16384);
    reverb->late[1][4] = coefficient(words, 0x5e, 16384);
    reverb->late[1][5] = coefficient(words, 0x5f, 16384);
    reverb->late_mix = coefficient(words, 0x33, 16384);
    reverb->early_mix = coefficient(words, 0x34, 16384);
#ifdef FMPM_SHARED_EFFECT_HISTORY
    reverb->delay = ram;
    return packed_samples;
#else
    return 0;
#endif
}

#ifdef FMPM_REVERB_PACKED
/* Advance all delay cursors once for the longest contiguous span. The
 * arithmetic kernel then walks each line without checking its end or age
 * on every sample. Reads and writes to a shared line keep their order. */
static unsigned delay_span(struct fmpm_reverb *reverb, float *port[48],
                           float zero[REVERB_SPAN], float discard[REVERB_SPAN], unsigned frames)
{
    unsigned span = frames < REVERB_SPAN ? frames : REVERB_SPAN;
    unsigned elapsed = reverb->elapsed;
    port[INPUT_WRITE] = discard;
    for (unsigned i = 0; i < sizeof(allpass_write); ++i)
        port[allpass_write[i]] = discard;
    for (unsigned i = 0; i < reverb->feedback_lines; ++i)
        port[feedback_write[i]] = discard;
    for (unsigned i = 0; i < reverb->active_port_count; ++i) {
        unsigned tap = reverb->active_ports[i];
        unsigned age = reverb->ports[tap].age;
        unsigned limit;
        if (age == REVERB_WRITE || elapsed >= age) {
            unsigned head = reverb->ports[tap].head;
            port[tap] = reverb->delay + head;
            limit = reverb->ports[tap].end - head;
        } else {
            port[tap] = zero;
            limit = age - elapsed;
        }
        if (limit < span)
            span = limit;
    }
    for (unsigned i = 0; i < reverb->active_port_count; ++i) {
        unsigned tap = reverb->active_ports[i];
        if (port[tap] == zero)
            continue;
        unsigned next = reverb->ports[tap].head + span;
        if (next == reverb->ports[tap].end)
            next = reverb->ports[tap].start;
        reverb->ports[tap].head = (uint16_t)next;
    }
    reverb->elapsed = elapsed + span < FMPM_REVERB_SAMPLES ? elapsed + span : FMPM_REVERB_SAMPLES;
    return span;
}
#define DELAY_READ(tap) port[(tap)][frame]
#define DELAY_WRITE(tap, value) (port[(tap)][frame] = (float)(value))
#else
static inline unsigned delay_index(const struct fmpm_reverb *reverb, unsigned tap)
{
    return (reverb->cursor + reverb->offset[tap]) & (FMPM_REVERB_SAMPLES - 1);
}

static inline fmpm_reverb_real delay_read(const struct fmpm_reverb *reverb, unsigned tap)
{
#ifndef FMPM_REVERB_WIDE_RING
    if (reverb->elapsed < reverb->first_write_age[tap])
        return 0;
#endif
    return reverb->delay[delay_index(reverb, tap)];
}

static inline void delay_write(struct fmpm_reverb *reverb, unsigned tap, fmpm_reverb_real value)
{
    reverb->delay[delay_index(reverb, tap)] = (float)value;
}
#define DELAY_READ(tap) delay_read(reverb, (tap))
#define DELAY_WRITE(tap, value) delay_write(reverb, (tap), (value))
#endif

static inline fmpm_reverb_real allpass(struct fmpm_reverb *reverb, unsigned stage, fmpm_reverb_real input
#ifdef FMPM_REVERB_PACKED
                                     , float *const port[48], unsigned frame
#endif
                                     )
{
    if ((reverb->allpass_mask & (1u << stage)) == 0) {
        DELAY_WRITE(allpass_write[stage], 0);
        return input;
    }
    fmpm_reverb_real delayed = DELAY_READ(allpass_read[stage]);
    const fmpm_reverb_real *c = reverb->allpass[stage];
    DELAY_WRITE(allpass_write[stage], c[2] * input + c[3] * delayed);
    return c[0] * input + c[1] * delayed;
}

#ifdef FMPM_REVERB_PACKED
#define ALLPASS(stage, sample) allpass(reverb, (stage), (sample), port, frame)
#else
#define ALLPASS(stage, sample) allpass(reverb, (stage), (sample))
#endif

static void process_span(struct fmpm_reverb *reverb, unsigned frames, const float *input, float *wet
#ifdef FMPM_REVERB_PACKED
                        , float *const port[48]
#endif
                        )
{
    float *history = reverb->history;
    const fmpm_reverb_real *c = reverb->input;

    for (unsigned frame = 0; frame < frames; ++frame) {
        fmpm_reverb_real high = (c[0] * history[1] + c[1] * input[frame]) + c[2] * history[0];
        fmpm_reverb_real low = (c[3] * history[2] + c[4] * high) + c[5] * history[1];
        history[0] = input[frame];
        history[1] = (float)high;
        history[2] = (float)low;
        DELAY_WRITE(INPUT_WRITE, low);
        fmpm_reverb_real signal = ALLPASS(0, DELAY_READ(INPUT_READ));
        signal = ALLPASS(1, signal);

        for (unsigned line = 0; line < reverb->feedback_lines; ++line) {
            const fmpm_reverb_real *p = reverb->feedback[line];
            fmpm_reverb_real delayed = DELAY_READ(feedback_read[line]);
            fmpm_reverb_real next = ((p[0] * signal + p[1] * delayed) +
                                     p[2] * history[3 + line]) + p[3] * history[9 + line];
            DELAY_WRITE(feedback_write[line], next);
            history[3 + line] = (float)delayed;
            history[9 + line] = (float)next;
        }
        fmpm_reverb_real early[2] = {0}, late[2] = {0};
        for (unsigned channel = 0; channel < 2; ++channel) {
            for (unsigned i = 0; i < 6; ++i)
                late[channel] += reverb->late[channel][i] * DELAY_READ(late_taps[channel][i]);
            for (unsigned i = 0; i < 4; ++i)
                early[channel] += reverb->early[channel][i] * DELAY_READ(early_taps[channel][i]);
        }
        for (unsigned channel = 0; channel < 2; ++channel) {
            fmpm_reverb_real mixed = reverb->late_mix * late[channel] + reverb->early_mix * early[channel];
            unsigned stage = 2 + 2 * channel;
            mixed = ALLPASS(stage, mixed);
            mixed = ALLPASS(stage + 1, mixed);
            wet[2 * frame + channel] = (float)(mixed * reverb->return_gain[channel]);
        }
#ifndef FMPM_REVERB_PACKED
        reverb->cursor = (reverb->cursor - 1) & (FMPM_REVERB_SAMPLES - 1);
#ifndef FMPM_REVERB_WIDE_RING
        if (reverb->elapsed < FMPM_REVERB_SAMPLES)
            ++reverb->elapsed;
#endif
#endif
    }
}


void fmpm_reverb_process(struct fmpm_reverb *reverb, unsigned frames, const float *input, float *wet)
{
#ifdef FMPM_REVERB_PACKED
    float *port[48];
    float zero[REVERB_SPAN] = {0};
    float discard[REVERB_SPAN];
    while (frames) {
        unsigned span = delay_span(reverb, port, zero, discard, frames);
        process_span(reverb, span, input, wet, port);
        frames -= span;
        input += span;
        wet += 2 * span;
    }
#else
    process_span(reverb, frames, input, wet);
#endif
}

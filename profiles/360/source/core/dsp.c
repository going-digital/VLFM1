/* Recovered String and Pipe synthesis equations. */
#include "coefficients.h"
#include "dsp/locations.h"
#include "memory.h"
#include "patch_bank.h"

#include <float.h>
#if !defined(FMPM_RENDER_PIPELINE) || defined(PLAT_HOST)
#define FMPM_DSP_RAM_CODE
#define FMPM_DSP_FAR(fn) (fn)
#else
#define FMPM_DSP_RAM_CODE __attribute__((section(".app_ram")))
#define FMPM_DSP_FAR(fn) ((__typeof__(&(fn)))dsp_ram_function((void *)&(fn)))
static inline __attribute__((always_inline)) void *dsp_ram_function(void *fn)
{
    void *volatile held = fn;
    return held;
}
#endif

#pragma STDC FP_CONTRACT OFF

_Static_assert(sizeof(float) == 4 && FLT_MANT_DIG == 24, "IEEE binary32 required");
_Static_assert(sizeof(double) == 8 && DBL_MANT_DIG == 53, "IEEE binary64 required");

static inline __attribute__((always_inline)) uint32_t float_bits(float value)
{
    return ((union { float value; uint32_t bits; }){.value = value}).bits;
}

static inline __attribute__((always_inline)) float float_from_bits(uint32_t bits)
{
    return ((union { float value; uint32_t bits; }){.bits = bits}).value;
}

static inline __attribute__((always_inline)) bool finite_float(float value)
{
    return (float_bits(value) & UINT32_C(0x7f800000)) != UINT32_C(0x7f800000);
}

static inline __attribute__((always_inline)) int32_t signed32(uint32_t bits) { return bits <= INT32_MAX ? (int32_t)bits : -1 - (int32_t)~bits; }

#ifdef FMPM_COMPENSATED_DSP
#ifndef FMPM_EXPERIMENTAL_DSP
#error "FMPM_COMPENSATED_DSP requires FMPM_EXPERIMENTAL_DSP"
#endif
#define DSP_INLINE inline __attribute__((always_inline))
#else
#define DSP_INLINE inline
#endif

static DSP_INLINE uint64_t dsp_load(struct fmpm_dsp *v, uint32_t address, unsigned bytes)
{
    uint32_t offset = address - (0xc0000000u + FMPM_DSP_START);
    if (offset >= sizeof(v->memory) || bytes > sizeof(v->memory) - offset) {
        v->failed = true;
        return 0;
    }
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    if ((offset & 3u) == 0 && (bytes == 4 || bytes == 8)) {
        const void *source = __builtin_assume_aligned(v->memory + offset, sizeof(uint32_t));
        uint32_t first;
        __builtin_memcpy(&first, source, sizeof(first));
        if (bytes == 4)
            return first;
        uint32_t second;
        __builtin_memcpy(&second, (const uint8_t *)source + sizeof(first), sizeof(second));
        return first | (uint64_t)second << 32;
    }
#endif
    uint64_t word = 0;
    for (unsigned i = 0; i < bytes; ++i)
        word |= (uint64_t)v->memory[offset + i] << (8 * i);
    return word;
}

static DSP_INLINE void dsp_store(struct fmpm_dsp *v, uint32_t address, uint64_t bits, unsigned bytes)
{
    uint32_t offset = address - (0xc0000000u + FMPM_DSP_START);
    if (offset >= sizeof(v->memory) || bytes > sizeof(v->memory) - offset) {
        v->failed = true;
        return;
    }
#if defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
    if ((offset & 3u) == 0 && (bytes == 4 || bytes == 8)) {
        void *destination = __builtin_assume_aligned(v->memory + offset, sizeof(uint32_t));
        uint32_t first = (uint32_t)bits;
        __builtin_memcpy(destination, &first, sizeof(first));
        if (bytes == 8) {
            uint32_t second = (uint32_t)(bits >> 32);
            __builtin_memcpy((uint8_t *)destination + sizeof(first), &second, sizeof(second));
        }
        return;
    }
#endif
    for (unsigned i = 0; i < bytes; ++i)
        v->memory[offset + i] = (uint8_t)(bits >> (8 * i));
}

#ifdef FMPM_COMPENSATED_DSP
typedef uint64_t dsp_real;
typedef float post_real;
#include "dsp/compensated_math.inc"
#elif defined(FMPM_EXPERIMENTAL_DSP)
typedef float dsp_real;
#include "dsp/fast_math.inc"
#else
typedef double dsp_real;
#include "dsp/reference_math.inc"
#endif

#ifndef FMPM_COMPENSATED_DSP
typedef dsp_real post_real;
static inline dsp_real fp_from_int(int32_t value) { return (dsp_real)value; }
static inline float fp_out(dsp_real value) { return (float)value; }
#endif

#ifdef FMPM_COMPENSATED_DSP
#define DSP_READ static DSP_INLINE
#else
#define DSP_READ static
#endif

DSP_READ dsp_real dsp_fload(struct fmpm_dsp *v, uint32_t address, unsigned bytes)
{
    return fp_from_bits(v, dsp_load(v, address, bytes), bytes);
}

DSP_READ dsp_real dsp_parameter(struct fmpm_dsp *v, unsigned index)
{
    return dsp_fload(v, 0xc00937c0u + index * 4, 4);
}

DSP_READ dsp_real dsp_state(struct fmpm_dsp *v, uint32_t address) { return dsp_fload(v, address, 4); }
DSP_READ uint64_t dsp_stateBits(struct fmpm_dsp *v, uint32_t address) { return dsp_load(v, address, 4); }
#undef DSP_READ
#if FMPM_TONE_OPTIMISATIONS
static DSP_INLINE uint64_t dsp_constantBits(struct fmpm_dsp *v, uint32_t address)
{
    switch (address) {
#include "generated_dsp_constants.inc"
    default: return dsp_stateBits(v, address);
    }
}
static DSP_INLINE dsp_real dsp_constant(struct fmpm_dsp *v, uint32_t address)
{
    return fp_from_bits(v, dsp_constantBits(v, address), 4);
}
#else
#define dsp_constant dsp_state
#define dsp_constantBits dsp_stateBits
#endif
#define dsp_storeState dsp_store
#define dsp_coefficient dsp_parameter

#ifdef FMPM_COMPENSATED_DSP
// Keep the general product out of the inlined scaling sites.
static FMPM_DSP_RAM_CODE __attribute__((noinline)) dsp_real scale_fallback(struct fmpm_dsp *v, dsp_real value, uint32_t bits)
{
    return fp_mul(v, value, fp_from_bits(v, bits, 4));
}
#endif

static DSP_INLINE dsp_real scale_power_of_two(struct fmpm_dsp *v, dsp_real value, uint32_t address, float factor)
{
#ifdef FMPM_COMPENSATED_DSP
    const uint32_t bits = (uint32_t)dsp_constantBits(v, address);
    const uint32_t magnitude = (uint32_t)(value >> 32) & UINT32_C(0x7fffffff);
    const uint32_t minimum = float_bits(0x1p-64f), limit = float_bits(0x1p64f);
    // In this range, multiplication by 2, 16 or 32768 has no product error.
    // Keep the original rounding and zero handling when combining the two words.
    if (bits == float_bits(factor) && magnitude - minimum < limit - minimum) {
        /* Both words already form a normalized pair. This exact normal
         * scaling preserves the rounding interval and its midpoint parity. */
        return ds(ds_hi(value) * factor, ds_lo(value) * factor + 0.0f);
    }
    if (bits == float_bits(factor) && magnitude == 0)
        return ds_renormalize(ds_hi(value) * factor, 0.0f + ds_lo(value) * factor);
    return scale_fallback(v, value, bits);
#else
    (void)factor;
    return fp_mul(v, value, dsp_constant(v, address));
#endif
}

static DSP_INLINE dsp_real scale_delay(struct fmpm_dsp *v, dsp_real value)
{
#ifdef FMPM_COMPENSATED_DSP
    uint32_t bits = (uint32_t)dsp_constantBits(v, CONSTANT_DELAY_LENGTH);
    if (bits == UINT32_C(0x45000000)) {
        // The ROM's 2048 factor scales both words exactly in the delay range.
        return ds(ds_hi(value) * 2048.0f, ds_lo(value) * 2048.0f);
    }
    return fp_mul(v, value, fp_from_bits(v, bits, 4));
#else
    return fp_mul(v, value, dsp_constant(v, CONSTANT_DELAY_LENGTH));
#endif
}

static inline __attribute__((always_inline)) bool within_unit(uint32_t bits) { return (bits & 0x7fffffffu) < 0x3f800000u; }

static inline __attribute__((always_inline)) bool flushes(uint32_t bits)
{
    uint32_t magnitude = bits & 0x7fffffffu;
    return (bits & 0x80000000u) ? magnitude <= 0x2f800000u : magnitude < 0x2f800000u;
}

struct clip_result {
    dsp_real live;
    uint32_t bits, probe;
};

static FMPM_DSP_RAM_CODE struct clip_result clip_live(struct fmpm_dsp *v, dsp_real live)
{
    uint32_t bits = (uint32_t)fp_bits(v, live, 4);
    if (within_unit(bits))
        return (struct clip_result){live, bits, bits};
    /* Negative NaNs select the same upper clip word as unordered floats. */
    bool negative = bits - UINT32_C(0xbf800000) <= UINT32_C(0x40000000);
    uint32_t bound = (uint32_t)dsp_load(v, negative ? CONSTANT_CLIP_MIN : CONSTANT_CLIP_MAX, 4);
    return (struct clip_result){fp_from_bits(v, bound, 4), bound, bits};
}

static FMPM_DSP_RAM_CODE dsp_real commit_bounded(struct fmpm_dsp *v, uint32_t address, dsp_real live)
{
    uint32_t bits = (uint32_t)fp_bits(v, live, 4);
    if (!within_unit(bits)) {
        bits = (uint32_t)dsp_load(v, bits & 0x80000000u ? CONSTANT_CLIP_MIN : CONSTANT_CLIP_MAX, 4);
        dsp_store(v, address, bits, 4);
        return fp_from_bits(v, bits, 4);
    }
    if (bits != 0 && flushes(bits)) {
        dsp_store(v, address, 0, 4);
        return dsp_constant(v, CONSTANT_ZERO);
    }
    dsp_store(v, address, bits, 4);
    return live;
}

struct generated_noise {
    dsp_real source;
    uint64_t next_bits;
};
struct gated_noise {
    dsp_real level;
    uint64_t next_bits;
};
struct pressure_inputs {
    uint32_t reed_drive_bits;
    uint32_t old_slit;
    dsp_real residual_argument, shape_bias, slit_scale;
};
struct pressure_result {
    dsp_real residual_pressure, fresh_shape;
    uint32_t fresh_shape_bits;
};
struct string_sample {
    post_real live;
    uint32_t bits;
};

// clang-format off
#include "dsp/pressure_lookup.inc"
#include "dsp/waveguide.inc"
#include "dsp/smoother.inc"
#include "dsp/periods.inc"
#include "dsp/waveguide_return.inc"
#include "dsp/noise.inc"
#include "dsp/pressure_feed.inc"
#include "dsp/reed.inc"
#if FMPM_NOISE_WORKER
#include "dsp/autonomous_noise.inc"
#endif
#include "dsp/equations.inc"

/* Keep the post-processing equations on the single-precision FPU in the
 * compensated build. Only the instrument's feedback core uses residuals. */
#ifdef FMPM_COMPENSATED_DSP
#define post_add(v,a,b) ((a) + (b))
#define post_sub(v,a,b) ((a) - (b))
#define post_mul(v,a,b) ((a) * (b))
#define post_from_bits(v,bits,width) float_from_bits((uint32_t)(bits))
#define post_bits(v,value,width) float_bits(value)

static inline uint32_t post_integer(struct fmpm_dsp *v, float value, unsigned width)
{
    (void)v;
    (void)width;
    if (!(value >= -0x1p31f && value < 0x1p31f))
        return UINT32_C(0x80000000);
    int32_t whole = (int32_t)value;
    return (uint32_t)(whole - ((float)whole > value));
}

static inline float post_fload(struct fmpm_dsp *v, uint32_t address, unsigned width)
{
    return float_from_bits((uint32_t)dsp_load(v, address, width));
}

#define post_state(v,address) post_fload(v, address, 4)
#define post_parameter(v,index) post_fload(v, 0xc00937c0u + 4 * (index), 4)
#define post_coefficient post_parameter
#else
#define post_add fp_add
#define post_sub fp_sub
#define post_mul fp_mul
#define post_from_bits fp_from_bits
#define post_bits fp_bits
#define post_integer fp_integer
#define post_fload dsp_fload
#define post_state dsp_state
#define post_parameter dsp_parameter
#define post_coefficient dsp_coefficient
#endif

#include "dsp/string_post.inc"
#include "dsp/pipe_post.inc"
// clang-format on

#if defined(FMPM_FM1) && !defined(PLAT_HOST)
static __attribute__((noinline)) void clear_dsp_region(void *memory, size_t bytes)
{
    typedef uint32_t word_t __attribute__((may_alias));
    uint8_t *out = memory;
    const uint8_t *end = out + bytes;
    while (end - out >= 16 * (ptrdiff_t)sizeof(word_t)) {
        word_t *words = (word_t *)out;
#pragma clang loop unroll(full)
        for (unsigned i = 0; i < 16; ++i)
            words[i] = 0;
        out += 16 * sizeof(word_t);
    }
    for (; out != end; out += sizeof(word_t))
        *(word_t *)out = 0;
}
#else
static void clear_dsp_region(void *memory, size_t bytes)
{
    memset(memory, 0, bytes);
}
#endif

void fmpm_dsp_clear_waveguide_history(struct fmpm_dsp *v)
{
    enum { BANK_BYTES = WAVEGUIDE_SAMPLES * sizeof(uint32_t) };
    _Static_assert(BANK_SECONDARY == BANK_PRIMARY + BANK_BYTES &&
                   BANK_AUXILIARY == BANK_SECONDARY + BANK_BYTES,
                   "The three normal waveguide rings must be contiguous");
    clear_dsp_region(v->memory + (BANK_PRIMARY - (0xc0000000u + FMPM_DSP_START)), 3u * BANK_BYTES);
}

static int reset_voice(struct fmpm_dsp *v, unsigned mode, const uint8_t initial[FMPM_DSP_INIT_BYTES],
                       const uint8_t post[FMPM_DSP_POST_BYTES], bool clear_history)
{
    for (unsigned i = 0; i < FMPM_PRESSURE_MEMO_SLOTS; ++i) {
        v->shape_memo[i].valid = false;
        v->collision_memo[i].valid = false;
    }
    if (mode > 2)
        return -1;
    enum {
        INITIAL_PREFIX = FMPM_DSP_INITIAL_PREFIX,
        INITIAL_HEAD = FMPM_DSP_COEFFICIENT_BASE - FMPM_DSP_START,
        HISTORY_START = INITIAL_HEAD + INITIAL_PREFIX,
        INITIAL_TAIL = DSP_POST_INITIAL - (0xc0000000u + FMPM_DSP_START),
        POST_START = INITIAL_TAIL + FMPM_DSP_INIT_BYTES - INITIAL_PREFIX,
        POST_END = POST_START + FMPM_DSP_POST_BYTES
    };
    _Static_assert((INITIAL_PREFIX | INITIAL_HEAD | INITIAL_TAIL | POST_END | sizeof(*v)) % 4 == 0,
                   "DSP reset regions must be word aligned");
#if FMPM_TONE_OPTIMISATIONS
    _Static_assert(POST_END == FMPM_DSP_TONE_LATCHES, "The tone latches precede the post filter state");
    _Static_assert(DSP_STRING_HIGH_DELAY + 4u * 8192u == 0xc0000000u + FMPM_DSP_END,
                   "The shared delay history must end at the end of the DSP arena");
    if (clear_history) {
        clear_dsp_region(v->memory + POST_END, FMPM_DSP_POST_LATCHES);
        clear_dsp_region(v->memory + HISTORY_START, sizeof(v->memory) - HISTORY_START);
    }
    memset((uint8_t *)v + sizeof(v->memory), 0, sizeof(*v) - sizeof(v->memory));
#else
    _Static_assert(POST_END == DSP_POST_HISTORY - (0xc0000000u + FMPM_DSP_START),
                   "DSP initialization must end at the post delay history");
    _Static_assert(DSP_STRING_HIGH_DELAY + 4u * 8192u == DSP_POST_STATE_ADDRESS(0xc00aeef8u),
                   "DSP post state must follow the shared delay history");
    /* Parameter, routing, selector and EQ writes all land in the copied prefix.
     * Only the sample kernels write the cleared parts of the DSP memory. */
    if (clear_history) {
        clear_dsp_region(v->memory + INITIAL_PREFIX, INITIAL_TAIL - INITIAL_PREFIX);
        clear_dsp_region((uint8_t *)v + POST_END, sizeof(*v) - POST_END);
    } else {
        size_t memory_bytes = sizeof(v->memory);
        memset((uint8_t *)v + memory_bytes, 0, sizeof(*v) - memory_bytes);
    }
#endif
    memcpy(v->memory + INITIAL_HEAD, initial, INITIAL_PREFIX);
    memcpy(v->memory + INITIAL_TAIL, initial + INITIAL_PREFIX, FMPM_DSP_INIT_BYTES - INITIAL_PREFIX);
    memcpy(v->memory + POST_START, post, FMPM_DSP_POST_BYTES);
    dsp_store(v, 0xc0093db4, 0x3a400000, 4);
    v->mode = mode;
#if FMPM_TONE_OPTIMISATIONS
    /* A mode change after rendering clears the shared delay history. */
    v->fourth_zero = true;
    v->bounded_waveguides = true;
#if FMPM_NOISE_WORKER
    v->indexed_preview = validate_preview_schedule(v);
#endif
#endif
#ifdef FMPM_COMPENSATED_DSP
#ifdef FMPM_FM1
    v->moving_smoother_pairs = ALL_SMOOTHER_PAIRS; /* build_fm1.py verifies the bundled layout. */
#else
    v->moving_smoother_pairs = cacheable_smoother(v) ? ALL_SMOOTHER_PAIRS : UNCACHED_SMOOTHER;
#endif
#endif
    return 0;
}

int fmpm_dsp_reset(struct fmpm_dsp *v, unsigned mode, const uint8_t initial[FMPM_DSP_INIT_BYTES],
                   const uint8_t post[FMPM_DSP_POST_BYTES])
{
    return reset_voice(v, mode, initial, post, true);
}

int fmpm_dsp_reload(struct fmpm_dsp *v, unsigned mode, const uint8_t initial[FMPM_DSP_INIT_BYTES],
                    const uint8_t post[FMPM_DSP_POST_BYTES])
{
    return reset_voice(v, mode, initial, post, v->history_dirty);
}

int fmpm_dsp_parameter(struct fmpm_dsp *v, unsigned index, float value, bool target)
{
    if (index >= FMPM_DSP_PARAMETER_COUNT || !finite_float(value))
        return -1;
    uint32_t address = (target ? 0xc0093a58u : 0xc00937c0u) + index * 4;
    uint32_t bits = float_bits(value);
#ifdef FMPM_COMPENSATED_DSP
    unsigned pair = fast_smoother_pair(index);
    bool tracks_change = pair != 0;
#ifdef FMPM_FM1
    bool affects_period = !target && blended_period_input(index);
    tracks_change = true;
#endif
    if (tracks_change && v->moving_smoother_pairs != UNCACHED_SMOOTHER && dsp_load(v, address, 4) != bits) {
        v->moving_smoother_pairs |= pair;
#ifdef FMPM_FM1
        v->stationary_smoother[index / 32u] &= ~(UINT32_C(1) << (index % 32u));
        if (pair) {
            unsigned first = 2u * (unsigned)__builtin_ctz(pair);
            unsigned position = first + (index != fast_indices[first]);
            v->stationary_fast_smoother &= (uint16_t)~(1u << position);
        }
        if (affects_period)
            v->blended_period_valid = false;
#endif
    }
#endif
    dsp_store(v, address, bits, 4);
    return 0;
}

void fmpm_dsp_string_resonator(struct fmpm_dsp *v, const struct fmpm_string_resonator *config)
{
    for (unsigned i = 0; i < 4; ++i) {
        dsp_store(v, 0xc0093d58u + 8 * i, config->delay[i], 4);
        dsp_store(v, 0xc0093d5cu + 8 * i, config->delay[i], 4);
        fmpm_dsp_parameter(v, 0x01 + i, config->weight[i] * 0x1p-15f, false);
        fmpm_dsp_parameter(v, 0x1b + i, config->low_input[i] * 0x1p-15f, false);
        fmpm_dsp_parameter(v, 0x1f + i, config->decay[i] * 0x1p-15f, false);
        fmpm_dsp_parameter(v, 0x6c + i, config->low_pole[i] * 0x1p-15f, false);
    }
    fmpm_dsp_parameter(v, 0x14, config->phase[0] * 0x1p-15f, false);
    fmpm_dsp_parameter(v, 0x15, config->phase[1] * 0x1p-15f, false);
    fmpm_dsp_parameter(v, 0x23, 32767 * 0x1p-15f, false);
    fmpm_dsp_parameter(v, 0x24, config->dry * 0x1p-15f, false);
    fmpm_dsp_parameter(v, 0xa3, config->wet * 0x1p-15f, false);
    v->string_resonator = true;
}

void fmpm_dsp_transition_speeds(struct fmpm_dsp *v, float crossfade, float interpolation)
{
    /* The VL70-m's plane 6 selects rate group 5 on the period blend
     * and group 1 on the live pressure and amplitude coefficients.
     * The ROM also writes interpolation group 3, unused in its three images. */
    dsp_store(v, 0xc00945a0u + 5 * 4, float_bits(crossfade), 4);
    dsp_store(v, 0xc00945a0u + 1 * 4, float_bits(interpolation), 4);
    v->transition_timing = true;
}

struct fmpm_dsp_attack_seed fmpm_dsp_attack_seed(struct fmpm_dsp *v)
{
    return (struct fmpm_dsp_attack_seed){
        .graham_argument = (uint32_t)dsp_stateBits(v, 0xc00937c0u + 4u * PARAMETER_GRAHAM_FUNCTION_ARGUMENT),
        .pressure_input_gain = (uint32_t)dsp_stateBits(v, 0xc00937c0u + 4u * PARAMETER_PRESSURE_INPUT_GAIN),
        .smoother_entry = (uint32_t)dsp_stateBits(v, 0xc0094d4cu),
    };
}

void fmpm_dsp_restore_attack_seed(struct fmpm_dsp *v, const struct fmpm_dsp_attack_seed *seed)
{
    fmpm_dsp_parameter(v, PARAMETER_GRAHAM_FUNCTION_ARGUMENT, float_from_bits(seed->graham_argument), false);
    fmpm_dsp_parameter(v, PARAMETER_PRESSURE_INPUT_GAIN, float_from_bits(seed->pressure_input_gain), false);
    dsp_store(v, 0xc0094d4cu, seed->smoother_entry, 4);
}

int fmpm_dsp_route(struct fmpm_dsp *v, unsigned selected, unsigned modulation)
{
    if (selected > 5 || modulation > 5)
        return -1;
    dsp_store(v, 0xc0093dac, selected + 1, 4);
    dsp_store(v, 0xc0093db0, modulation + 1, 4);
    return 0;
}

int fmpm_dsp_reset_selector(struct fmpm_dsp *v, unsigned selector, bool enabled)
{
    if (selector < 1 || selector > 3)
        return -1;
    dsp_store(v, 0xc0093da0u + 4 * (selector - 1), enabled, 4);
    return 0;
}

static FMPM_DSP_RAM_CODE __attribute__((noinline)) float tone_sample(struct fmpm_dsp *v)
{
#if defined(FMPM_FM1) && defined(FMPM_RENDER_PIPELINE)
    /* Factory and Custom voice recall both map the VL model field to
     * String or Pipe. The standalone retained-tap probe has no FM-1 route. */
    dsp_real value = core_waveguide(v, v->mode == 1);
#else
    dsp_real value = v->mode == 2 ? core_retained(v) : core_waveguide(v, v->mode == 1);
#endif
    return fp_out(value);
}

int fmpm_dsp_sample(struct fmpm_dsp *v, uint32_t cursor, float *sample)
{
    v->history_dirty = true;
    v->failed = false;
    dsp_store(v, STATE_SAMPLE_CURSOR, cursor, 4);
    *sample = FMPM_DSP_FAR(tone_sample)(v);
    return v->failed || !finite_float(*sample) ? -1 : 0;
}

static FMPM_DSP_RAM_CODE float routed_sample(struct fmpm_dsp *v, uint32_t source, float raw)
{
    if (source == 1)
        return raw;
    if (source < 2 || source > 6) {
        v->failed = true;
        return 0.0f;
    }
    return float_from_bits((uint32_t)dsp_load(v, 0xc0093dbcu + 4 * (source - 2), 4));
}

static FMPM_DSP_RAM_CODE __attribute__((noinline)) float post_sample(struct fmpm_dsp *v, float raw)
{
    dsp_store(v, STATE_TONE_OUTPUT, float_bits(raw), 4);
    float selected = routed_sample(v, (uint32_t)dsp_load(v, 0xc0093dac, 4), raw);
    float auxiliary = routed_sample(v, (uint32_t)dsp_load(v, 0xc0093db0, 4), raw);
    uint32_t cursor = (uint32_t)dsp_stateBits(v, STATE_SAMPLE_CURSOR);
    dsp_storeState(v, STATE_WRAPPED_CURSOR, cursor & 2047, 4);
    post_real value = v->mode == 0 ? string_post(v, selected, cursor, (uint32_t)dsp_load(v, 0xc0093db8, 4)) :
                                    pipe_post(v, selected, auxiliary, raw, cursor);
    return (float)value;
}

int fmpm_dsp_post(struct fmpm_dsp *v, uint32_t cursor, float raw, float *sample)
{
    v->history_dirty = true;
    v->failed = false;
    dsp_store(v, STATE_SAMPLE_CURSOR, cursor, 4);
    *sample = FMPM_DSP_FAR(post_sample)(v, raw);
    return v->failed || !finite_float(*sample) ? -1 : 0;
}

int fmpm_dsp_render_frame(struct fmpm_dsp *v, uint32_t cursor, float *sample)
{
    v->history_dirty = true;
    v->failed = false;
    dsp_store(v, STATE_SAMPLE_CURSOR, cursor, 4);
    float tone = FMPM_DSP_FAR(tone_sample)(v);
    if (v->failed || !finite_float(tone))
        return -1;
    *sample = FMPM_DSP_FAR(post_sample)(v, tone);
    return v->failed || !finite_float(*sample) ? -1 : 0;
}

#ifdef FMPM_RENDER_PIPELINE
static inline __attribute__((always_inline)) int tone_frame(
    struct fmpm_dsp *v, uint32_t cursor, struct fmpm_post_input *post,
    uint32_t source, uint32_t modulation)
{
    v->history_dirty = true;
    v->failed = false;
    dsp_store(v, STATE_SAMPLE_CURSOR, cursor, 4);
    post->mixed_on_worker = v->defer_pressure_output;
    v->pressure_output = post->mixed_on_worker ? &post->pressure_output : NULL;
    float tone = tone_sample(v);
    v->pressure_output = NULL;
    if (v->failed || !finite_float(tone))
        return -1;
    if (!post->mixed_on_worker)
        dsp_store(v, STATE_TONE_OUTPUT, float_bits(tone), 4);
    post->routing = source | modulation << 4;
    post->raw = tone;
    post->selected = routed_sample(v, source, tone);
    post->auxiliary = routed_sample(v, modulation, tone);
    post->string_source = v->mode == 0 ? (uint32_t)dsp_load(v, 0xc0093db8, 4) : 0;
    return v->failed ? -1 : 0;
}

static inline __attribute__((always_inline)) float post_frame(struct fmpm_dsp *v, uint32_t cursor, const struct fmpm_post_input *post)
{
    return (float)(v->mode == 0 ? string_post(v, post->selected, cursor, post->string_source) :
                                 pipe_post(v, post->selected, post->auxiliary, post->raw, cursor));
}
FMPM_DSP_RAM_CODE int fmpm_dsp_tone_batch(struct fmpm_dsp *v, uint32_t cursor, struct fmpm_post_input *post, unsigned count)
{
    /* The caller drains the whole batch before an edit or coefficient
     * tick can replace either output selector. */
    uint32_t source = (uint32_t)dsp_load(v, 0xc0093dac, 4);
    uint32_t modulation = (uint32_t)dsp_load(v, 0xc0093db0, 4);
    /* Only the two programmed routes can observe a tone snapshot. */
    v->batch_output_mask = (uint8_t)((1u << (source & 7)) | (1u << (modulation & 7)));
    unsigned i = 0;
    for (; i < count; ++i)
        if (tone_frame(v, cursor - i, post + i, source, modulation) != 0)
            break;
    v->batch_output_mask = 0;
    return i == count ? 0 : -1;
}
FMPM_DSP_RAM_CODE int fmpm_dsp_post_batch(struct fmpm_dsp *v, uint32_t cursor, struct fmpm_post_input *post,
                             unsigned count, float *mono)
{
    for (unsigned i = 0; i < count; ++i) {
        if (post[i].mixed_on_worker) {
            uint32_t bits = pressure_output_mix(v, &post[i].pressure_output);
            post[i].raw = float_from_bits(bits);
            if ((post[i].routing & 15u) == 1)
                post[i].selected = post[i].raw;
            if ((post[i].routing >> 4) == 1)
                post[i].auxiliary = post[i].raw;
            if (v->mode == 0)
                post[i].string_source = bits;
            dsp_store(v, STATE_TONE_OUTPUT, bits, 4);
        }
        float sample = post_frame(v, cursor - i, post + i);
        if (!finite_float(sample))
            return -1;
        mono[i] = sample;
    }
    return 0;
}
#endif

#include "dsp/coefficient_delivery.inc"

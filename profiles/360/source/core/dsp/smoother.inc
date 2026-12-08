static FMPM_DSP_RAM_CODE uint32_t smooth_value(struct fmpm_dsp *v, uint32_t current_bits, uint32_t target_bits,
                             uint32_t rate, uint32_t rate_bank)
{
    if (v->transition_timing && rate_bank == 0xc00945a0u && (rate == 1 || rate == 5)) {
        const float current = float_from_bits(current_bits);
        const float target = float_from_bits(target_bits);
        const float step = float_from_bits((uint32_t)dsp_load(v, rate_bank + 4 * rate, 4));
        const float updated = current + (target - current) * step;
        /* The slowest setting can fall below one float step near the target. */
        return updated == current ? target_bits : float_bits(updated);
    }
#ifdef FMPM_COMPENSATED_DSP
    if (current_bits == target_bits)
        return current_bits;
    /* The coefficient slew is the same one-pole recurrence as the
     * waveguide filter. Reuse its exact Q15 path on close inputs. */
    uint32_t step = (uint32_t)dsp_load(v, rate_bank + 4 * rate, 4);
    return (uint32_t)fp_bits(v, fp_lowpass_word(v, target_bits, current_bits, step), 4);
#else
    dsp_real current = fp_from_bits(v, current_bits, 4);
    dsp_real target = fp_from_bits(v, target_bits, 4);
#ifdef FMPM_EXPERIMENTAL_DSP
    if (current == target)
        return current_bits;
#endif
    dsp_real value = fp_add(v, fp_mul(v, fp_sub(v, target, current), dsp_fload(v, rate_bank + rate * 4, 4)), current);
    return (uint32_t)fp_bits(v, value, 4);
#endif
}

static FMPM_DSP_RAM_CODE uint32_t smooth_current(struct fmpm_dsp *v, uint32_t index)
{
    return (uint32_t)dsp_load(v, 0xc00937c0u + index * 4, 4);
}

static FMPM_DSP_RAM_CODE uint32_t smooth_update(struct fmpm_dsp *v, uint32_t index, uint32_t current, uint32_t rate, uint32_t rate_bank)
{
    uint32_t target = (uint32_t)dsp_load(v, 0xc0093a58u + index * 4, 4);
    return smooth_value(v, current, target, rate, rate_bank);
}

static FMPM_DSP_RAM_CODE uint32_t smooth_commit(struct fmpm_dsp *v, uint32_t index, uint32_t bits, uint32_t zero)
{
    uint32_t written = flushes(bits) ? zero : bits;
    dsp_store(v, 0xc00937c0u + index * 4, written, 4);
    return written;
}

#if defined(FMPM_COMPENSATED_DSP) && defined(FMPM_FM1)
static inline __attribute__((always_inline)) bool blended_period_input(unsigned index)
{
    return (index >= PARAMETER_PERIOD_BASE_A && index <= PARAMETER_PERIOD_FINE_B) ||
        index == PARAMETER_PERIOD_BLEND ||
        index == PARAMETER_PRIMARY_PERIOD_RATIO_A || index == PARAMETER_PRIMARY_PERIOD_RATIO_B ||
        index == PARAMETER_SCALED_PERIOD_RATIO_A || index == PARAMETER_SCALED_PERIOD_RATIO_B;
}
#endif

#ifdef FMPM_COMPENSATED_DSP
#define FAST_SMOOTHER_PAIRS(pair) \
    pair(0, 130, 165)             \
    pair(1, 117, 74)              \
    pair(2, 138, 106)             \
    pair(3, 7, 22)                \
    pair(4, 24, 164)              \
    pair(5, 148, 149)             \
    pair(6, 151, 152)

#define FAST_PAIR_INDICES(number, first, second) first, second,
static const uint8_t fast_indices[] = {FAST_SMOOTHER_PAIRS(FAST_PAIR_INDICES)};
#undef FAST_PAIR_INDICES

#define FAST_PAIR_MASK(number, first, second) [first] = 1u << number, [second] = 1u << number,
static const uint8_t fast_pair_masks[FMPM_DSP_PARAMETER_COUNT] = {FAST_SMOOTHER_PAIRS(FAST_PAIR_MASK)};
#undef FAST_PAIR_MASK
#undef FAST_SMOOTHER_PAIRS

enum { ALL_SMOOTHER_PAIRS = (1u << (sizeof(fast_indices) / 2)) - 1,
       UNCACHED_SMOOTHER = UINT8_MAX };

static inline __attribute__((always_inline)) unsigned fast_smoother_pair(unsigned index)
{
    return index < FMPM_DSP_PARAMETER_COUNT ? fast_pair_masks[index] : 0;
}

#ifndef FMPM_FM1
static bool cacheable_smoother(struct fmpm_dsp *v)
{
    if (dsp_load(v, 0xc0094498u, 4) != 0xc0093fd8u ||
        dsp_load(v, 0xc0094d4cu, 4) != 0xc00945c8u ||
        dsp_load(v, 0xc0094af8u, 4) != 0xc0094750u)
        return false;
    /* The two schedules must be disjoint and the fast rates must be immutable. */
    for (unsigned i = 0; i < sizeof(fast_indices); ++i)
        if (dsp_load(v, 0xc0093f68u + i * 8, 4) != fast_indices[i] ||
            dsp_load(v, 0xc0093f6cu + i * 8, 4) >= 10)
            return false;
    for (uint32_t entry = 0xc00945c8u; entry < 0xc0094750u; entry += 8)
        if (fast_smoother_pair((uint32_t)dsp_load(v, entry, 4)))
            return false;
    return true;
}
#endif
#endif

#if defined(FMPM_COMPENSATED_DSP) && defined(FMPM_FM1)
static FMPM_DSP_RAM_CODE bool smooth_fast_pairs(struct fmpm_dsp *v)
{
    /* The FM-1 builder checks the bundled indices and rates in this exact order. */
    static const uint8_t rates[] = {1, 1, 1, 1, 1, 2, 1, 4, 4, 5, 4, 4, 4, 4};
    _Static_assert(sizeof(rates) == sizeof(fast_indices), "One rate per fast smoother coefficient");
    const unsigned first_period_pair = 1u << 3;
    for (unsigned moving = v->moving_smoother_pairs; moving; moving &= moving - 1) {
        if (v->failed)
            return false;
        unsigned pair = (unsigned)__builtin_ctz(moving);
        unsigned bit = 1u << pair;
        unsigned first = fast_indices[pair * 2], second = fast_indices[pair * 2 + 1];
        unsigned first_bit = 1u << (pair * 2);
        unsigned second_bit = first_bit << 1;
        unsigned stationary = v->transition_timing ? 0 : v->stationary_fast_smoother;
        /* Read both currents before committing either update. */
        uint32_t current_a = smooth_current(v, first);
        uint32_t current_b = smooth_current(v, second);
        uint32_t a = stationary & first_bit ? current_a : smooth_update(v, first, current_a, rates[pair * 2], 0xc00945a0);
        uint32_t b = stationary & second_bit ? current_b : smooth_update(v, second, current_b, rates[pair * 2 + 1], 0xc00945a0);
        a = flushes(a) ? 0 : a;
        b = flushes(b) ? 0 : b;
        /* Track settling separately even when the other half of the pair moves. */
        if (a == current_a)
            stationary |= first_bit;
        if (b == current_b)
            stationary |= second_bit;
        v->stationary_fast_smoother |= (uint16_t)stationary;
        if ((stationary & (first_bit | second_bit)) == (first_bit | second_bit)) {
            v->moving_smoother_pairs &= ~bit;
            continue;
        }
        /* In the first period pair only the second coefficient affects the cache. */
        if (bit > first_period_pair || (bit == first_period_pair && b != current_b))
            v->blended_period_valid = false;
        dsp_store(v, 0xc00937c0u + first * 4, a, 4);
        dsp_store(v, 0xc00937c0u + second * 4, b, 4);
    }
    return true;
}
#else
static FMPM_DSP_RAM_CODE bool smooth_fast_pairs(struct fmpm_dsp *v)
{
    const uint32_t begin = 0xc0093f68u;
#ifdef FMPM_COMPENSATED_DSP
    unsigned moving = v->moving_smoother_pairs;
    if (!moving)
        return true;
#endif
    uint32_t end = (uint32_t)dsp_load(v, 0xc0094498, 4);
    if (end > begin) {
        uint32_t paired_end = end - 8;
        uint32_t entry = begin;
        for (; entry < paired_end; entry += 16) {
            if (v->failed)
                return false;
#ifdef FMPM_COMPENSATED_DSP
            unsigned bit = 0;
            if (moving != UNCACHED_SMOOTHER) {
                bit = 1u << ((entry - begin) / 16);
                if (!(moving & bit))
                    continue;
            }
#endif
            uint32_t first = (uint32_t)dsp_load(v, entry, 4);
            uint32_t second = (uint32_t)dsp_load(v, entry + 8, 4);
            /* Read both currents before committing either update. */
            uint32_t current_a = smooth_current(v, first);
            uint32_t current_b = smooth_current(v, second);
            uint32_t a = smooth_update(v, first, current_a, (uint32_t)dsp_load(v, entry + 4, 4), 0xc00945a0);
            uint32_t b = smooth_update(v, second, current_b, (uint32_t)dsp_load(v, entry + 12, 4), 0xc00945a0);
            a = flushes(a) ? 0 : a;
            b = flushes(b) ? 0 : b;
#ifdef FMPM_COMPENSATED_DSP
            /* Rounding can leave a coefficient stationary before it reaches its target. */
            if (bit && a == current_a && b == current_b) {
                v->moving_smoother_pairs &= ~bit;
                continue;
            }
#endif
            dsp_store(v, 0xc00937c0u + first * 4, a, 4);
            dsp_store(v, 0xc00937c0u + second * 4, b, 4);
        }
        if (entry == paired_end) {
            uint32_t index = (uint32_t)dsp_load(v, entry, 4);
            uint32_t value = smooth_update(v, index, smooth_current(v, index),
                                           (uint32_t)dsp_load(v, entry + 4, 4), 0xc00945a0);
            smooth_commit(v, index, value, (uint32_t)dsp_load(v, 0xc0093e58, 4));
        }
    }
    return true;
}
#endif

static FMPM_DSP_RAM_CODE void smooth(struct fmpm_dsp *v)
{
    if (!smooth_fast_pairs(v))
        return;
    uint32_t entry = (uint32_t)dsp_load(v, 0xc0094d4c, 4);
    uint32_t index = (uint32_t)dsp_load(v, entry, 4);
#if defined(FMPM_COMPENSATED_DSP) && defined(FMPM_FM1)
    const uint32_t end = 0xc0094750u;
    /* The bundled slow schedule visits each slow coefficient independently.
     * Keep advancing it even when the current coefficient has settled. */
    uint32_t bit = UINT32_C(1) << (index % 32u);
    uint32_t *stationary = &v->stationary_smoother[index / 32u];
    if (!(*stationary & bit)) {
        uint32_t current = smooth_current(v, index);
        uint32_t value = smooth_update(v, index, current, 7, 0xc0094d00);
        uint32_t written = smooth_commit(v, index, value, (uint32_t)dsp_load(v, 0xc0093e58, 4));
        if (written == current)
            *stationary |= bit;
        else if (blended_period_input(index))
            v->blended_period_valid = false;
    }
#else
    uint32_t current = smooth_current(v, index);
    uint32_t value = smooth_update(v, index, current,
                                   (uint32_t)dsp_load(v, entry + 4, 4), 0xc0094d00);
    smooth_commit(v, index, value, (uint32_t)dsp_load(v, 0xc0093e58, 4));
    const uint32_t end = (uint32_t)dsp_load(v, 0xc0094af8, 4);
#endif
    uint32_t next = entry + 8;
    dsp_store(v, 0xc0094d4c, end > next ? next : 0xc00945c8u, 4);
}

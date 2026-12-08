/* The gate and the noise filters can run ahead of the reed. Only the
 * excitation gain and shape lookup depend on the reed's previous output. */
enum {
    NOISE_MULTIPLIER, NOISE_OFFSET, NOISE_GAIN, NOISE_LOW, NOISE_HIGH,
    GATE_RATE, GATE_GAIN, GATE_OFFSET, GATE_LEAK,
    GATE_LEVEL, GATE_RESET_PHASE, GATE_PHASE_STEP, GATE_SHAPE_SCALE,
};

static const uint8_t noise_parameters[] = {
    PARAMETER_NOISE_FEEDBACK_MULTIPLIER, PARAMETER_NOISE_FEEDBACK_OFFSET, PARAMETER_NOISE_SOURCE_GAIN,
    PARAMETER_BREATH_NOISE_LPF_CUTOFF, PARAMETER_BREATH_NOISE_HPF_CUTOFF,
    0x5a, 0x59, 0x58, 0x86,
};

static FMPM_DSP_RAM_CODE __attribute__((noinline)) void snapshot_noise(
    struct fmpm_dsp *v, struct fmpm_noise_state *state)
{
    state->latches.feedback = dsp_load(v, STATE_NOISE_FEEDBACK, 8);
    state->latches.lo = (uint32_t)dsp_stateBits(v, STATE_BREATH_NOISE_LOWPASS_HISTORY);
    state->latches.hi = (uint32_t)dsp_stateBits(v, STATE_BREATH_NOISE_HIGHPASS_HISTORY);
    state->latches.ramp = (uint32_t)dsp_stateBits(v, DSP_POST_INITIAL_ADDRESS(0xc009ce40u));
    state->latches.drive = (uint32_t)dsp_stateBits(v, DSP_POST_INITIAL_ADDRESS(0xc009ce44u));
    state->latches.phase = (uint32_t)dsp_stateBits(v, STATE_PRESSURE_GATE_PHASE);
    state->latches.gate = (uint32_t)dsp_stateBits(v, DSP_POST_INITIAL_ADDRESS(0xc009ce4cu));
    state->latches.reset = (dsp_stateBits(v, 0xc0093da0u) != 0) |
        (dsp_stateBits(v, STATE_NOISE_RESET_GATE) != 0) << 1 |
        (dsp_stateBits(v, 0xc0093da8u) != 0) << 2;
    for (unsigned i = 0; i < sizeof noise_parameters; i++) {
        unsigned index = noise_parameters[i];
        state->parameters[i] = smooth_current(v, index);
    }
    state->parameters[GATE_LEVEL] = (uint32_t)dsp_stateBits(v, 0xc00939d8u);
    state->parameters[GATE_RESET_PHASE] = (uint32_t)dsp_stateBits(v, 0xc00939dcu);
    state->parameters[GATE_PHASE_STEP] = (uint32_t)dsp_stateBits(v, STATE_PRESSURE_GATE_STEP);
    state->parameters[GATE_SHAPE_SCALE] = (uint32_t)dsp_stateBits(v, DSP_POST_INITIAL_ADDRESS(0xc009ce88u));
#if FMPM_Q31_NOISE
    const uint32_t feedback = state->parameters[NOISE_MULTIPLIER];
    const uint32_t offset = state->parameters[NOISE_OFFSET];
    state->feedback_q23 = (feedback & UINT32_C(0x7fffffff)) <= UINT32_C(0x3f800000) ?
        noise_q23_coefficient(feedback) : 0;
    state->offset_q23 = (offset & UINT32_C(0x7fffffff)) <= UINT32_C(0x3f800000) ?
        noise_q23_coefficient(offset) : 0;
#endif
}

/* The FM-1 image has a fixed slow schedule. Validate the direct lookup
 * before using it. The generic procedure remains for other images. */
static const struct { uint32_t entry; uint8_t parameter, slot; } noise_schedule[] = {
    {0xc00946c8u, PARAMETER_BREATH_NOISE_HPF_CUTOFF, NOISE_HIGH},
    {0xc00946d0u, PARAMETER_BREATH_NOISE_LPF_CUTOFF, NOISE_LOW},
    {0xc00946d8u, PARAMETER_NOISE_SOURCE_GAIN, NOISE_GAIN},
    {0xc0094700u, 0x5a, GATE_RATE},
    {0xc0094708u, 0x59, GATE_GAIN},
    {0xc0094710u, 0x58, GATE_OFFSET},
};

enum { SLOW_SCHEDULE_BYTES = 0x188u };
static inline unsigned slow_schedule_distance(uint32_t current, uint32_t entry)
{
    return (entry >= current ? entry - current : entry + SLOW_SCHEDULE_BYTES - current) / 8u;
}

static bool validate_preview_schedule(struct fmpm_dsp *v)
{
    unsigned noise_entries = 0, period_entries = 0;
    for (uint32_t entry = 0xc00945c8u; entry < 0xc0094750u; entry += 8) {
        unsigned parameter = (uint32_t)dsp_stateBits(v, entry);
        if (blended_period_input(parameter)) {
            if ((entry != 0xc0094648u || parameter != PARAMETER_PERIOD_FINE_A) &&
                (entry != 0xc0094650u || parameter != PARAMETER_PERIOD_FINE_B))
                return false;
            ++period_entries;
        }
        for (unsigned i = 0; i < sizeof noise_schedule / sizeof *noise_schedule; ++i) {
            if (parameter == noise_schedule[i].parameter) {
                if (entry != noise_schedule[i].entry || dsp_stateBits(v, entry + 4) != 7)
                    return false;
                ++noise_entries;
            }
        }
    }
    return noise_entries == sizeof noise_schedule / sizeof *noise_schedule && period_entries == 2;
}

static bool moves_at_slow_slot(struct fmpm_dsp *v, unsigned parameter)
{
    uint32_t value = smooth_current(v, parameter);
    return flushes(value) || value != (uint32_t)dsp_stateBits(v, 0xc0093a58u + parameter * 4u);
}

/* The job writes its own snapshot. The tone core still performs all of
 * the original smoothing writes, in the original order. */
static uint8_t stable_waveguide_taps(struct fmpm_dsp *v, unsigned count,
                                     struct fmpm_noise_preview *job)
{
    job->endpoint_taps = 0;
    if (v->mode == 2 || !v->blended_period_valid)
        return 0;
    if (!v->skip_smoothing) {
        if (v->moving_smoother_pairs & 0x78u)
            return 0;
        uint32_t entry = (uint32_t)dsp_stateBits(v, 0xc0094d4cu);
        if (v->indexed_preview) {
            if ((slow_schedule_distance(entry, 0xc0094648u) < count && moves_at_slow_slot(v, PARAMETER_PERIOD_FINE_A)) ||
                (slow_schedule_distance(entry, 0xc0094650u) < count && moves_at_slow_slot(v, PARAMETER_PERIOD_FINE_B)))
                return 0;
        } else {
            for (unsigned i = 0; i < count; ++i) {
                unsigned index = (uint32_t)dsp_stateBits(v, entry);
                if (blended_period_input(index)) {
                    uint32_t current = smooth_current(v, index);
                    if (current != (uint32_t)dsp_stateBits(v, 0xc0093a58u + index * 4) || flushes(current))
                        return 0;
                }
                entry += 8;
                if (entry == 0xc0094750u)
                    entry = 0xc00945c8u;
            }
        }
    }
    /* Preview only reads samples older than this batch. At frame i the
     * nearest read is cursor - i + advance + whole. For short delays,
     * stop as soon as that address can reach the batch's first write. */
    const uint32_t maximum = float_bits((float)(2045 - count) / 2048.0f);
    const dsp_real left = dsp_state(v, STATE_PERIOD_COMPLEMENT_WEIGHT);
    const dsp_real right = dsp_coefficient(v, PARAMETER_PERIOD_BLEND);
    const bool only_a = left == ds(1.0f, 0.0f) && right == 0;
    const bool only_b = left == 0 && right == ds(1.0f, 0.0f);
    const bool unit_delay = dsp_constantBits(v, CONSTANT_DELAY_LENGTH) == UINT32_C(0x45000000);
    if (!unit_delay)
        return 0;
    uint8_t mask = 0;
    for (unsigned i = 0; i < 4; ++i) {
        uint32_t a = waveguide_period(v, i, false);
        uint32_t b = waveguide_period(v, i, true);
        bool endpoint = (only_a && b <= UINT32_C(0x3f800000)) ||
                        (only_b && a <= UINT32_C(0x3f800000));
        uint32_t nearest;
        if (endpoint) {
            nearest = only_a ? a : b;
            if (nearest > maximum)
                continue;
        } else {
            if (a > maximum || b > maximum)
                continue;
            nearest = a < b ? a : b;
        }
        unsigned frames = (uint32_t)(float_from_bits(nearest) * 2048.0f) + taps[i].advance;
        if (!frames)
            continue;
        job->tap_until[i] = frames < count ? frames : count;
        mask |= 1u << i;
        if (endpoint)
            job->endpoint_taps |= 1u << i;
    }
    return mask;
}

bool fmpm_dsp_preview_noise(struct fmpm_dsp *v, struct fmpm_noise_preview *job, unsigned count, uint32_t cursor)
{
    if (!count || count > FMPM_NOISE_PREVIEW_FRAMES)
        return false;
    job->ready = 0;
    job->count = count;
    job->cursor = cursor;
    job->preview_taps = stable_waveguide_taps(v, count, job);
    job->tap_first = 0;
    for (unsigned i = 0; i < sizeof noise_parameters; ++i)
        if (!v->skip_smoothing && (v->moving_smoother_pairs & fast_smoother_pair(noise_parameters[i])))
            return false;
    FMPM_DSP_FAR(snapshot_noise)(v, &job->state);

    job->changes = false;
    if (v->skip_smoothing)
        return true;
    if (v->indexed_preview) {
        uint32_t entry = (uint32_t)dsp_stateBits(v, 0xc0094d4cu);
        for (unsigned i = 0; i < sizeof noise_schedule / sizeof *noise_schedule; ++i) {
            unsigned frame = slow_schedule_distance(entry, noise_schedule[i].entry);
            unsigned parameter = noise_schedule[i].parameter;
            if (frame >= count || !moves_at_slow_slot(v, parameter))
                continue;
            unsigned slot = noise_schedule[i].slot;
            uint32_t now = job->state.parameters[slot];
            uint32_t next = FMPM_DSP_FAR(smooth_update)(v, parameter, now, 7, 0xc0094d00u);
            next = flushes(next) ? (uint32_t)dsp_stateBits(v, 0xc0093e58u) : next;
            if (next == now)
                continue;
            if (!job->changes)
                memset(job->change, UINT8_MAX, count);
            job->changes = true;
            job->change[frame] = (uint8_t)slot;
            job->next[frame] = next;
        }
        return true;
    }
    /* Only these parameters participate in the bundled slow schedule. */
    static const uint8_t scheduled[] = {
        [88] = GATE_OFFSET + 1, [89] = GATE_GAIN + 1, [90] = GATE_RATE + 1,
        [PARAMETER_BREATH_NOISE_HPF_CUTOFF] = NOISE_HIGH + 1,
        [PARAMETER_BREATH_NOISE_LPF_CUTOFF] = NOISE_LOW + 1,
        [PARAMETER_NOISE_SOURCE_GAIN] = NOISE_GAIN + 1,
    };
    uint32_t entry = (uint32_t)dsp_stateBits(v, 0xc0094d4cu);
    unsigned count_changes = 0;
    for (unsigned i = 0; i < count; i++) {
        job->change[i] = UINT8_MAX;
        if (v->skip_smoothing)
            continue;
        unsigned index = (uint32_t)dsp_stateBits(v, entry);
        if (index < sizeof scheduled && scheduled[index]) {
            unsigned k = scheduled[index] - 1;
            uint32_t now = job->state.parameters[k];
            uint32_t target = (uint32_t)dsp_stateBits(v, 0xc0093a58u + index * 4);
            if (target != now || flushes(now)) {
                uint32_t next = FMPM_DSP_FAR(smooth_update)(v, index, now, 7, 0xc0094d00u);
                next = flushes(next) ? (uint32_t)dsp_stateBits(v, 0xc0093e58u) : next;
                if (next != now) {
                    job->change[i] = (uint8_t)k;
                    job->next[i] = next;
                    ++count_changes;
                }
            }
        }
        entry += 8;
        if (entry == 0xc0094750u)
            entry = 0xc00945c8u;
    }
    job->changes = count_changes != 0;
    return true;
}

static inline void noise_memory_barrier(void)
{
#ifndef PLAT_HOST
    __asm__ volatile("csync" ::: "memory");
#endif
}

/* Both readers on the tone core use the same published prefix. Once
 * synchronised, that prefix stays immutable until the job completes. */
static DSP_INLINE bool noise_frame_ready(struct fmpm_dsp *v, const struct fmpm_noise_preview *preview,
                                         unsigned frame)
{
    if (frame >= v->noise_ready) {
        unsigned ready = preview->ready;
#if defined(PLAT_HOST) && FMPM_NOISE_SIM_DELAY
        if (frame < 2)
            ready = 0;
        else if (frame < 5 && ready > FMPM_NOISE_PREVIEW_STEP)
            ready = FMPM_NOISE_PREVIEW_STEP;
#endif
        if (ready > frame && ready <= preview->count &&
            (ready == 1u || ready == preview->count || ready % FMPM_NOISE_PREVIEW_STEP == 0)) {
            noise_memory_barrier();
            v->noise_ready = (uint8_t)ready;
        }
    }
    return frame < v->noise_ready;
}

static FMPM_DSP_RAM_CODE __attribute__((noinline)) bool compute_noise_frame(
    struct fmpm_dsp *v, struct fmpm_noise_state *state, struct fmpm_noise_frame *out)
{
    const uint32_t *p = state->parameters;
    uint64_t previous = state->latches.feedback;
    uint32_t multiplier = p[NOISE_MULTIPLIER], offset = p[NOISE_OFFSET], gain = p[NOISE_GAIN];
    if ((multiplier & 0x7fffffffu) > 0x3f800000u ||
        (offset & 0x7fffffffu) > 0x3f800000u || (gain & 0x7fffffffu) > 0x3f800000u)
        return false;
#if FMPM_Q31_NOISE
    dsp_real source = ds(noise_q31_output((uint32_t)previous, gain), 0.0f);
    state->latches.feedback = state->latches.reset & 2u ? 0 :
        noise_q31_advance((uint32_t)previous, state->feedback_q23, state->offset_q23);
#else
    uint64_t affine = noise_add(noise_multiply(previous, multiplier), noise_widen(offset));
    dsp_real source = fp_from_bits(v, noise_multiply(previous, gain), 8);
    state->latches.feedback = state->latches.reset & 2u ? 0 : noise_wrap(affine);
#endif

    dsp_real low = fp_from_bits(v, state->latches.lo, 4);
    dsp_real low_step = fp_mul(v, fp_sub(v, source, low), fp_from_bits(v, p[NOISE_LOW], 4));
    state->latches.lo = (uint32_t)fp_bits(v, fp_add(v, low_step, low), 4);
    low = fp_from_bits(v, state->latches.lo, 4);
    dsp_real next_high = fp_lowpass_word(v, state->latches.lo, state->latches.hi, p[NOISE_HIGH]);
    state->latches.hi = (uint32_t)fp_bits(v, next_high, 4);
    out->filtered = feed_clip_value(v, fp_sub(v, low, next_high));

    const dsp_real half = ds(0.5f, 0.0f);
    const dsp_real rate = fp_from_bits(v, p[GATE_RATE], 4);
    const uint32_t rate_exponent = (p[GATE_RATE] >> 23) & 255u;
    const dsp_real rate_step = rate_exponent - 7u < 248u ?
        fp_from_bits(v, p[GATE_RATE] - (6u << 23), 4) : fp_mul(v, rate, ds(0x1p-6f, 0.0f));
    const dsp_real turns = fp_add(v, rate_step, fp_from_bits(v, state->latches.ramp, 4));
    uint32_t turn_magnitude = (uint32_t)(turns >> 32) & UINT32_C(0x7fffffff);
    dsp_real cycle = turns;
    /* A normalized pair whose leading word is strictly inside (-1, 1)
     * folds by zero. In this normal range subtracting zero preserves the
     * stored Yamaha word, including the sign of any nonzero residual. */
    if (turn_magnitude - UINT32_C(0x20000000) >= UINT32_C(0x1f800000)) {
        dsp_real folded = fp_from_int(signed32(fp_integer(v, fp_add(v, fp_mul(v, turns, half), half), 4)));
        cycle = fp_sub(v, turns, fp_mul(v, folded, ds(2.0f, 0.0f)));
    }
    state->latches.ramp = state->latches.reset & 4u ? 0 : (uint32_t)fp_bits(v, cycle, 4);

    dsp_real shaped_gain = 0;
    /* With zero gain, bounded ramps never observe the table. The unit
     * delay and nonlinear scale bound the index offset to [-512, 512]. */
    if ((p[GATE_GAIN] << 1) != 0 ||
        (state->latches.ramp & UINT32_C(0x7fffffff)) > UINT32_C(0x3f800000) ||
        (p[GATE_SHAPE_SCALE] & UINT32_C(0x7fffffff)) > UINT32_C(0x3c800000) ||
        dsp_constantBits(v, CONSTANT_NONLINEAR_SCALE) != UINT32_C(0x41800000) ||
        dsp_constantBits(v, CONSTANT_DELAY_LENGTH) != UINT32_C(0x45000000)) {
        const dsp_real shape_scale = fp_from_bits(v, p[GATE_SHAPE_SCALE], 4);
        dsp_real cycle_product = fp_mul(v, fp_from_bits(v, state->latches.ramp, 4), shape_scale);
        dsp_real position = scale_delay(v, scale_power_of_two(v, cycle_product, CONSTANT_NONLINEAR_SCALE, 16.0f));
        uint32_t integer = fp_integer(v, position, 4);
        uint32_t lookup = 0x3c00u + integer;
        if (lookup >= 0x4000u)
            return false;
        if ((p[GATE_GAIN] << 1) != 0) {
            dsp_real fraction = fp_sub(v, position, fp_from_int(signed32(integer)));
            const int32_t from = pressure_q15(v, lookup);
            const int32_t to = pressure_q15(v, lookup + 1);
            dsp_real base = pressure_from_q15(v, from);
            dsp_real delta = pressure_from_q15(v, to - from);
            dsp_real shape;
            if (from == to || fraction == 0)
                shape = base;
            else if (!pressure_fixed_blend((int16_t)from, (int16_t)to, fraction, &shape))
                shape = fp_add(v, fp_mul(v, delta, fraction), base);
            shaped_gain = fp_mul(v, shape, fp_from_bits(v, p[GATE_GAIN], 4));
        }
    }

    uint32_t phase = state->latches.phase, step = p[GATE_PHASE_STEP];
    uint32_t next_phase = (uint32_t)fp_bits(v, fp_add(v, fp_from_bits(v, phase, 4), fp_from_bits(v, step, 4)), 4);
    if (next_phase == 0 && ((phase ^ step) == 0x80000000u || (phase | step) == 0x80000000u))
        next_phase = 0x80000000u;
    next_phase = feed_clip_word(v, next_phase);
    state->latches.phase = state->latches.reset & 1u ? p[GATE_RESET_PHASE] : next_phase;
    dsp_real drive = fp_add(v, shaped_gain, fp_from_bits(v, p[GATE_OFFSET], 4));
    uint32_t drive_bits = (uint32_t)fp_bits(v, scale_power_of_two(v, drive, CONSTANT_DOUBLE_SCALE, 2.0f), 4);
    out->drive = state->latches.drive;
    state->latches.drive = drive_bits < 0x3f800000u ? drive_bits :
                 drive_bits & 0x80000000u ? 0 : (uint32_t)dsp_constantBits(v, CONSTANT_CLIP_MAX);
    dsp_real gate = fp_from_bits(v, state->latches.gate, 4);
    dsp_real drop = fp_mul(v, gate, fp_from_bits(v, p[GATE_LEAK], 4));
    uint32_t on = next_phase & 0x80000000u ? 0 : p[GATE_LEVEL];
    dsp_real next_gate = fp_add(v, fp_sub(v, gate, drop), fp_from_bits(v, on, 4));
    state->latches.gate = feed_clip_flushed(v, (uint32_t)fp_bits(v, next_gate, 4));
    out->gate = state->latches.gate;
    state->latches.reset = 0;
    return true;
}

/* Publish the first sample as soon as it is available. Its checkpoint
 * stays separate from the regular pairs so that a scalar fallback can
 * consume it even while the producer finishes the second sample. */
static inline __attribute__((always_inline)) const struct fmpm_noise_latches *noise_checkpoint(
    const struct fmpm_noise_preview *job, unsigned frames)
{
    return frames == 1u ? &job->first_checkpoint : &job->checkpoints[(frames - 1u) / FMPM_NOISE_PREVIEW_STEP];
}

FMPM_DSP_RAM_CODE void fmpm_dsp_compute_noise(struct fmpm_dsp *v, struct fmpm_noise_preview *job)
{
    for (unsigned i = 0; i < job->count; ++i) {
        if (job->changes) {
            unsigned index = job->change[i];
            if (index != UINT8_MAX)
                job->state.parameters[index] = job->next[i];
        }
        if (!compute_noise_frame(v, &job->state, &job->frames[i]))
            return;
        if (job->preview_taps && i >= job->tap_first)
            for (unsigned path = PATH_PRIMARY; path <= PATH_SCALED; ++path)
                if ((job->preview_taps & (1u << path)) && i < job->tap_until[path])
                    job->returns[i][path] = job->endpoint_taps & (1u << path) ?
                        waveguide_endpoint_preview(v, path, job->cursor - i) :
                        waveguide_blended_word(v, path, job->cursor - i, false);
        unsigned produced = i + 1u;
        if (produced == 1u || produced % FMPM_NOISE_PREVIEW_STEP == 0 || produced == job->count) {
            volatile struct fmpm_noise_latches *checkpoint = produced == 1u ?
                &job->first_checkpoint : &job->checkpoints[i / FMPM_NOISE_PREVIEW_STEP];
            const struct fmpm_noise_latches *latches = &job->state.latches;
            checkpoint->feedback = latches->feedback;
            checkpoint->lo = latches->lo;
            checkpoint->hi = latches->hi;
            checkpoint->ramp = latches->ramp;
            checkpoint->drive = latches->drive;
            checkpoint->phase = latches->phase;
            checkpoint->gate = latches->gate;
            checkpoint->reset = latches->reset;
            noise_memory_barrier();
            job->ready = produced;
        }
    }
}

static FMPM_DSP_RAM_CODE __attribute__((noinline)) void commit_noise_state(
    struct fmpm_dsp *v, const struct fmpm_noise_latches *state)
{
    dsp_store(v, STATE_NOISE_RESET_GATE, 0, 4);
    dsp_store(v, 0xc0093da0u, 0, 4);
    dsp_store(v, 0xc0093da8u, 0, 4);
    noise_commit(v, state->feedback);
    dsp_store(v, STATE_BREATH_NOISE_LOWPASS_HISTORY, state->lo, 4);
    dsp_store(v, STATE_BREATH_NOISE_HIGHPASS_HISTORY, state->hi, 4);
    dsp_store(v, STATE_PRESSURE_GATE_PHASE, state->phase, 4);
    dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce40u), state->ramp, 4);
    dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce44u), state->drive, 4);
    dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce4cu), state->gate, 4);
}

void fmpm_dsp_commit_noise(struct fmpm_dsp *v, const struct fmpm_noise_preview *job)
{
    if (v->noise_used) {
        noise_memory_barrier();
        FMPM_DSP_FAR(commit_noise_state)(v, noise_checkpoint(job, job->count));
    }
}

static inline unsigned noise_bucket(uint32_t bits)
{
    return (bits >> 8 ^ bits >> 13 ^ bits >> 19 ^ bits >> 24) & (FMPM_NOISE_MEMO_SLOTS - 1u);
}

static inline bool noise_map_matches(const struct fmpm_noise_map *map, uint32_t input, uint32_t gain, uint32_t offset)
{
    return map->valid && map->input == input && map->gain == gain && map->offset == offset;
}

static FMPM_DSP_RAM_CODE __attribute__((noinline)) uint32_t noise_shape_lookup(
    struct fmpm_dsp *v, uint32_t previous, uint32_t gain, uint32_t scale)
{
    /* The negative half of the finite curve is clamped to the zero
     * position, even if earlier stages clip or round it to signed zero. */
    if ((previous ^ gain ^ scale) >> 31 &&
        (previous & UINT32_C(0x7fffffff)) < UINT32_C(0x3f800000) &&
        (gain & UINT32_C(0x7fffffff)) < UINT32_C(0x3f800000) &&
        (scale & UINT32_C(0x7fffffff)) < UINT32_C(0x3f800000))
        return pressure_bits(v, 0x3001u);
    /* Only the table cell is observable. The two rounded products
     * give the same cell as compensation if neither can cross a clip
     * threshold and the final position is separated from a boundary. */
    if ((previous & UINT32_C(0x7fffffff)) - UINT32_C(0x20000000) < UINT32_C(0x1f800000) &&
        (gain & UINT32_C(0x7fffffff)) - UINT32_C(0x20000000) < UINT32_C(0x1f800000) &&
        (scale & UINT32_C(0x7fffffff)) - UINT32_C(0x20000000) < UINT32_C(0x1f800000)) {
        float scaled = (float_from_bits(previous) * float_from_bits(gain)) * 16.0f;
        if ((float_bits(scaled) & UINT32_C(0x7fffffff)) < UINT32_C(0x3f7fff00)) {
            float position = (scaled * float_from_bits(scale)) * 32768.0f;
            if (position > 0x1p-9f && position < 4096.0f - 0x1p-9f) {
                uint32_t whole = (uint32_t)(int32_t)position;
                float fraction = position - (float)whole;
                if (fraction > 0x1p-9f && fraction < 1.0f - 0x1p-9f)
                    return pressure_bits(v, 0x3001u + whole);
            }
        }
    }
    dsp_real shape = fp_mul(v, fp_from_bits(v, previous, 4), fp_from_bits(v, gain, 4));
    shape = feed_clip_value(v, scale_power_of_two(v, shape, CONSTANT_NONLINEAR_SCALE, 16.0f));
    shape = fp_mul(v, shape, fp_from_bits(v, scale, 4));
    uint32_t bits = (uint32_t)fp_bits(v, shape, 4);
    if (bits >= 0x3f800000u)
        shape = dsp_constant(v, bits & 0x80000000u ? CONSTANT_ZERO : CONSTANT_CLIP_MAX);
    dsp_real position = scale_power_of_two(v, shape, CONSTANT_PCM_SCALE, 32768.0f);
    return pressure_bits(v, 0x3001u + fp_integer(v, position, 4));
}

static FMPM_DSP_RAM_CODE __attribute__((noinline)) void apply_noise_frame(
    struct fmpm_dsp *v, const struct fmpm_noise_frame *frame)
{
    uint32_t old_scale = (uint32_t)dsp_stateBits(v, DSP_POST_INITIAL_ADDRESS(0xc009ce2cu));
    uint32_t gain = smooth_current(v, 0x67u);
    uint32_t bias = smooth_current(v, 0x49u);
    struct fmpm_noise_map *scale = &v->noise_scale[noise_bucket(old_scale)];
    if (!noise_map_matches(scale, old_scale, gain, bias)) {
        dsp_real product = fp_mul(v, fp_from_bits(v, old_scale, 4), fp_from_bits(v, gain, 4));
        dsp_real sum = fp_add(v, product, fp_from_bits(v, bias, 4));
        uint32_t bits = feed_clip_word(v, (uint32_t)fp_bits(v, sum, 4));
        *scale = (struct fmpm_noise_map){old_scale, gain, bias, bits, true};
    }
    uint32_t scale_bits = scale->result;

    uint32_t previous = (uint32_t)dsp_stateBits(v, DSP_POST_INITIAL_ADDRESS(0xc009ce28u));
    uint32_t shape_gain = smooth_current(v, 0x74u);
    uint32_t shape_scale = (uint32_t)dsp_stateBits(v, DSP_POST_INITIAL_ADDRESS(0xc009ce84u));
    struct fmpm_noise_map *shape = &v->noise_shape[noise_bucket(previous)];
    if (!noise_map_matches(shape, previous, shape_gain, shape_scale)) {
        uint32_t bits = noise_shape_lookup(v, previous, shape_gain, shape_scale);
        *shape = (struct fmpm_noise_map){previous, shape_gain, shape_scale, bits, !v->failed};
    }
    uint32_t shape_bits = shape->result;
    dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce28u), dsp_stateBits(v, STATE_FRESH_PRESSURE_SHAPE), 4);
    dsp_store(v, DSP_POST_INITIAL_ADDRESS(0xc009ce2cu), shape_bits, 4);
    dsp_store(v, 0xc0093dbcu, shape_bits, 4);

    dsp_store(v, STATE_PREVIOUS_PRESSURE_DRIVE, frame->drive, 4);
    dsp_store(v, STATE_PRESSURE_GATE_CONTROL, frame->gate, 4);
    dsp_store(v, 0xc0093dd4u, frame->gate, 4);
    uint32_t level = smooth_current(v, PARAMETER_BREATH_NOISE_LEVEL);
    dsp_real biased = dsp_constant(v, CONSTANT_HALF);
    /* The recurrence and its output latches above must tick even when the
     * noise gain is zero. Only the bounded contribution to the mix vanishes. */
    if ((level << 1) != 0 && (scale_bits << 1) != 0) {
        dsp_real noise = fp_mul(v, frame->filtered, fp_from_bits(v, scale_bits, 4));
        noise = fp_mul(v, noise, fp_from_bits(v, level, 4));
        biased = fp_add(v, noise, biased);
    }
    feed_store_clipped(v, STATE_BIASED_BREATH_NOISE, biased);
}

static FMPM_DSP_RAM_CODE __attribute__((noinline)) void prepare_breath_noise(struct fmpm_dsp *v)
{
    struct fmpm_noise_preview *preview = v->noise_preview;
    if (preview) {
        unsigned i = v->noise_frame++;
        if (noise_frame_ready(v, preview, i)) {
            apply_noise_frame(v, &preview->frames[i]);
            v->noise_used = true;
            return;
        }
        if (v->noise_used) {
            commit_noise_state(v, noise_checkpoint(preview, i));
            v->noise_used = false;
        }
    }
    struct fmpm_noise_state state;
    struct fmpm_noise_frame frame;
    snapshot_noise(v, &state);
    if (!compute_noise_frame(v, &state, &frame)) {
        v->failed = true;
        return;
    }
    commit_noise_state(v, &state.latches);
    apply_noise_frame(v, &frame);
}

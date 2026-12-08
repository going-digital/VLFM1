static FMPM_DSP_RAM_CODE struct string_sample string_clip(struct fmpm_dsp *v, post_real input, bool flush)
{
    uint32_t bits = (uint32_t)(post_bits(v, input, 4));
    if (!within_unit(bits)) {
        uint32_t bound = (uint32_t)(dsp_load(v, ((bits & 0x80000000) ? DSP_POST_INITIAL_ADDRESS(0xc009cea8u) : DSP_POST_INITIAL_ADDRESS(0xc009ceacu)), 4));
        return (struct string_sample){.live = post_from_bits(v, bound, 4), .bits = bound};
    }
    if (flush && flushes(bits) && bits != 0)
        return (struct string_sample){.live = post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce98u), 4), .bits = 0};
    return (struct string_sample){.live = input, .bits = bits};
}

static FMPM_DSP_RAM_CODE post_real string_commit(struct fmpm_dsp *v, uint32_t address, post_real input, bool bounded)
{
    uint32_t bits = (uint32_t)(post_bits(v, input, 4));
    if (bounded && !within_unit(bits)) {
        const uint64_t bound = dsp_load(v, ((bits & 0x80000000) ? DSP_POST_INITIAL_ADDRESS(0xc009cea8u) : DSP_POST_INITIAL_ADDRESS(0xc009ceacu)), 4);
        dsp_store(v, address, bound, 4);
        return post_fload(v, address, 4);
    }
    if (flushes(bits) && bits != 0) {
        dsp_store(v, address, 0, 4);
        return post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ce98u), 4);
    }
    dsp_store(v, address, bits, 4);
    return input;
}

static FMPM_DSP_RAM_CODE uint32_t string_enhancer(struct fmpm_dsp *v, float selected, uint32_t source_bits)
{
    const post_real source = post_mul(v, post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef04u), 4), post_parameter(v, 0x11));
    const post_real retain = post_sub(v, post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cea0u), 4), post_parameter(v, 0x0e));
    const post_real lowpass = string_commit(
        v, DSP_POST_STATE_ADDRESS(0xc00aef08u),
        post_add(v, post_mul(v, source, post_parameter(v, 0x0e)), post_mul(v, retain, post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef08u), 4))),
        false);
    const post_real highpass = string_clip(v, post_sub(v, source, lowpass), false).live;
    const post_real drive =
        string_clip(v, post_mul(v, post_mul(v, post_parameter(v, 0x0d), post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cec0u), 4)), highpass), false)
            .live;
    const post_real mixed = post_add(v, post_mul(v, post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aeefcu), 4), post_parameter(v, 0x56)),
                                post_mul(v, drive, post_parameter(v, 0x0c)));
    dsp_store(v, DSP_POST_STATE_ADDRESS(0xc00aeefcu), source_bits, 4);
    dsp_store(v, DSP_POST_STATE_ADDRESS(0xc00aef04u), float_bits(selected), 4);
    const post_real input = post_from_bits(v, string_clip(v, mixed, false).bits, 4);
    const post_real force = string_clip(v,
                                     post_sub(v, post_mul(v, input, post_parameter(v, 0x4d)),
                                            post_mul(v, post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef0cu), 4), post_parameter(v, 0x55))),
                                     false)
                             .live;
    const struct string_sample restoring = string_clip(v, post_sub(v, force, post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef10u), 4)), false);
    const post_real direct = post_add(v, post_mul(v, input, post_parameter(v, 0x50)),
                                 post_mul(v, post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef10u), 4), post_parameter(v, 0x51)));
    const post_real velocity = string_commit(
        v, DSP_POST_STATE_ADDRESS(0xc00aef0cu), post_add(v, post_mul(v, restoring.live, post_parameter(v, 0x4e)), post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef0cu), 4)),
        true);
    const post_real displacement = string_commit(
        v, DSP_POST_STATE_ADDRESS(0xc00aef10u), post_add(v, post_mul(v, velocity, post_parameter(v, 0x4e)), post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef10u), 4)), true);
    const post_real force_mix =
        post_add(v, direct, post_mul(v, post_from_bits(v, restoring.bits, 4), post_parameter(v, 0x52)));
    const post_real velocity_mix =
        post_add(v, force_mix, post_mul(v, post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef0cu), 4), post_parameter(v, 0x4f)));
    return string_clip(v, post_add(v, velocity_mix, post_mul(v, displacement, post_parameter(v, 0x53))), false).bits;
}

static FMPM_DSP_RAM_CODE uint32_t string_equalizer(struct fmpm_dsp *v, uint32_t enhanced)
{
    const post_real previous = post_mul(v, post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef14u), 4), post_parameter(v, 0x66));
    const post_real input = post_mul(v, previous, post_parameter(v, 0x9a));
    uint32_t history[6];
    history[0] = (uint32_t)(post_bits(v, input, 4));
    post_real output = input;
    // Five biquads, retaining the original first-section sum order.
    for (uint32_t j = 0; j < 5; ++j) {
        uint32_t i = (uint32_t)(j);
        const unsigned int c = 0xc0093cf0 + i * 20;
        const post_real x1 = post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef20u) + i * 4, 4);
        const post_real x2 = post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef24u) + i * 4, 4);
        const post_real y1 = post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef38u) + i * 4, 4);
        const post_real y2 = post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef3cu) + i * 4, 4);
        const post_real older =
            post_add(v, post_mul(v, x2, post_fload(v, c + 12, 4)), post_mul(v, y2, post_fload(v, c + 16, 4)));
        const post_real recent =
            (j == 0) ? (post_add(v, post_mul(v, y1, post_fload(v, c + 8, 4)), post_mul(v, x1, post_fload(v, c + 4, 4))))
                     : (post_add(v, post_mul(v, x1, post_fload(v, c + 4, 4)), post_mul(v, y1, post_fload(v, c + 8, 4))));
        const post_real feed = post_mul(v, output, post_fload(v, c, 4));
        const post_real sum =
            (j == 0) ? post_add(v, post_add(v, feed, older), recent) : post_add(v, post_add(v, recent, older), feed);
        const struct string_sample section = string_clip(v, post_mul(v, sum, post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cec0u), 4)), true);
        output = section.live;
        history[j + 1] = section.bits;
    }
    const post_real low_retain =
        post_sub(v, post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef18u), 4), post_mul(v, post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef18u), 4), post_parameter(v, 0x5b)));
    const post_real high_retain =
        post_sub(v, post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef1cu), 4), post_mul(v, post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef1cu), 4), post_parameter(v, 0x65)));
    const post_real low = post_add(v, low_retain,
                              post_mul(v, string_clip(v, post_mul(v, output, post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cec0u), 4)), false).live,
                                     post_parameter(v, 0x5b)));
    const post_real high = post_add(v, post_mul(v, low, post_parameter(v, 0x65)), high_retain);
    (void)string_commit(v, DSP_POST_STATE_ADDRESS(0xc00aef18u), low, false);
    const post_real band = post_sub(v, post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef18u), 4), high);
    (void)string_commit(v, DSP_POST_STATE_ADDRESS(0xc00aef1cu), high, false);
    for (uint32_t j = 0; j < 6; ++j) {
        uint32_t i = (uint32_t)(j);
        dsp_store(v, DSP_POST_STATE_ADDRESS(0xc00aef38u) + i * 4, dsp_load(v, DSP_POST_STATE_ADDRESS(0xc00aef20u) + i * 4, 4), 4);
        dsp_store(v, DSP_POST_STATE_ADDRESS(0xc00aef20u) + i * 4, history[j], 4);
    }
    dsp_store(v, DSP_POST_STATE_ADDRESS(0xc00aef14u), enhanced, 4);
    const post_real filtered = post_mul(v, string_clip(v, band, false).live, post_parameter(v, 0x4b));
    return string_clip(v,
                       post_mul(v, post_add(v, post_mul(v, previous, post_parameter(v, 0x08)), filtered),
                              post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009cebcu), 4)),
                       false)
        .bits;
}

static FMPM_DSP_RAM_CODE uint32_t string_resonator(struct fmpm_dsp *v, uint32_t input, uint32_t cursor)
{
    const uint32_t write = (cursor & 2047) * 4;
    post_real low[4];
    post_real returns[4];
    post_real weighted[4];
    for (uint32_t j = 0; j < 4; ++j) {
        uint32_t i = (uint32_t)(j);
        uint32_t delay = (uint32_t)(dsp_load(v, 0xc0093d5c + i * 8, 4));
        const post_real retained = post_mul(v, post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef54u) + i * 4, 4), post_parameter(v, 0x6c + i));
        const post_real tap = post_fload(v, DSP_STRING_LOW_DELAY + i * 8192 + ((cursor + delay) & 2047) * 4, 4);
        low[j] = string_commit(v, DSP_POST_STATE_ADDRESS(0xc00aef54u) + i * 4,
                               post_add(v, retained, post_mul(v, tap, post_parameter(v, 0x1b + i))), true);
        weighted[j] = post_mul(v, low[j], post_parameter(v, 1 + i));
    }
    const post_real low_sum = post_add(v, weighted[3], post_add(v, weighted[2], post_add(v, weighted[1], weighted[0])));
    const uint32_t low_output = string_clip(v, post_mul(v, low_sum, post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ceb8u), 4)), false).bits;
    for (uint32_t j = 0; j < 4; ++j) {
        uint32_t i = (uint32_t)(j);
        uint32_t delay = (uint32_t)(dsp_load(v, 0xc0093d58 + i * 8, 4));
        const post_real tap = post_fload(v, DSP_STRING_HIGH_DELAY + i * 8192 + ((cursor + delay) & 2047) * 4, 4);
        returns[j] = post_mul(v, tap, post_parameter(v, 0x1f + i));
        weighted[j] = post_mul(v, returns[j], post_parameter(v, 1 + i));
    }
    const post_real return_sum = post_add(v, post_add(v, weighted[2], weighted[3]), post_add(v, weighted[1], weighted[0]));
    const post_real excitation = post_mul(v, post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef50u), 4), post_parameter(v, 0x23));
    const uint32_t upper = string_clip(v,
                                       post_add(v, post_mul(v, return_sum, post_fload(v, DSP_POST_INITIAL_ADDRESS(0xc009ceb8u), 4)),
                                              post_mul(v, excitation, post_parameter(v, 0x14))),
                                       false)
                               .bits;
    const uint32_t lower =
        string_clip(v, post_add(v, post_mul(v, excitation, post_parameter(v, 0x15)), post_from_bits(v, low_output, 4)),
                    false)
            .bits;
    const post_real mixed = post_add(v, post_mul(v, post_from_bits(v, low_output, 4), post_parameter(v, 0xa3)),
                                post_mul(v, post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef50u), 4), post_parameter(v, 0x24)));
    const uint32_t output = string_clip(v, mixed, false).bits;
    for (uint32_t j = 0; j < 4; ++j) {
        uint32_t i = (uint32_t)(3 - j);
        dsp_store(v, DSP_STRING_LOW_DELAY + i * 8192 + write,
                  string_clip(v, post_sub(v, post_from_bits(v, upper, 4), returns[i]), false).bits, 4);
    }
    // Lower ring writes use the committed f32 lowpass states.
    for (uint32_t j = 0; j < 4; ++j) {
        uint32_t i = (uint32_t)(3 - j);
        dsp_store(
            v, DSP_STRING_HIGH_DELAY + i * 8192 + write,
            string_clip(v, post_sub(v, post_from_bits(v, lower, 4), post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef54u) + i * 4, 4)), false).bits,
            4);
    }
    dsp_store(v, DSP_POST_STATE_ADDRESS(0xc00aef50u), input, 4);
    return output;
}

static FMPM_DSP_RAM_CODE post_real string_post(struct fmpm_dsp *v, float selected, uint32_t cursor, uint32_t source_bits)
{
    const post_real output =
        post_from_bits(v, string_resonator(v, string_equalizer(v, string_enhancer(v, selected, source_bits)), cursor), 4);
    const post_real old_dc = post_fload(v, DSP_POST_STATE_ADDRESS(0xc00aef68u), 4);
    uint32_t dc = (uint32_t)(post_bits(
        v, post_add(v, post_mul(v, post_sub(v, output, old_dc), post_fload(v, 0xc0093db4, 4)), old_dc), 4));
    if (flushes(dc))
        dc = (uint32_t)(dsp_load(v, DSP_POST_INITIAL_ADDRESS(0xc009ce98u), 4));
    dsp_store(v, DSP_POST_STATE_ADDRESS(0xc00aef68u), dc, 4);
    const uint32_t filtered = string_clip(v, post_sub(v, output, post_from_bits(v, dc, 4)), false).bits;
    return post_mul(v, post_from_bits(v, filtered, 4), post_parameter(v, 0x05));
}

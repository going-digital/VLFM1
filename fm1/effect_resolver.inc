/* Captures provide the exact recorded coefficients for known settings.
 * The key contains only saved effect parameters. Edited or imported settings
 * outside that set use the algorithm-specific parameter lookups. */
struct fmpm_captured_effects {
    uint8_t reverb, delay, eq, drive, amp;
    struct fmpm_modulation_patch modulation;
};

#include "effect_profiles.inc"

enum { FMPM_CAPTURE_BLOCKS = 4, FMPM_CAPTURE_COUNT = sizeof(captured_profiles) / sizeof(captured_profiles[0]) };
static const struct fmpm_capture_block {
    const uint8_t *data;
    uint8_t start, width, count;
} fmpm_capture_blocks[FMPM_CAPTURE_BLOCKS] = {
#define BLOCK(i, start) {captured_block_##i[0], start, sizeof(captured_block_##i[0]), \
    sizeof(captured_block_##i) / sizeof(captured_block_##i[0])}
    BLOCK(0, 0), BLOCK(1, 20), BLOCK(2, 41), BLOCK(3, 80),
#undef BLOCK
};

static unsigned fmpm_capture_profile(const uint8_t *settings)
{
    uint8_t indices[FMPM_CAPTURE_BLOCKS];
    for (unsigned stage = 0; stage < FMPM_CAPTURE_BLOCKS; ++stage) {
        const struct fmpm_capture_block *block = &fmpm_capture_blocks[stage];
        unsigned row = 0;
        const uint8_t *data = block->data;
        while (row < block->count && memcmp(settings + block->start, data, block->width) != 0) {
            ++row;
            data += block->width;
        }
        if (row == block->count)
            return 0;
        indices[stage] = (uint8_t)row;
    }
    for (unsigned row = 0; row < FMPM_CAPTURE_COUNT; ++row)
        if (memcmp(captured_profiles[row], indices, sizeof(indices)) == 0)
            return row + 1;
    return 0;
}

static bool fmpm_effect_parameters_dirty;
static const struct fmpm_captured_effects *fmpm_effect_capture;

enum { FMPM_EDIT_MONO_DRIVE = 128 };

static inline bool fmpm_effect_parameter_matches(const uint8_t *settings, unsigned offset, uint8_t value, unsigned edited_type)
{
    if (settings[offset] == value)
        return true;
    switch (edited_type) {
    case 70: return offset == 44; /* Tremolo rate */
    case 73: case 74: return offset == 44 || offset == 52 || offset == 62; /* Variation drive */
    case 75: return offset == 44 || offset == 50 || offset == 62; /* Amp Simulator */
    case FMPM_EDIT_MONO_DRIVE: return offset == 82 || offset == 86 || offset == 91;
    case 81: return offset == 46 || offset == 48; /* Aural Exciter drive and mix */
    case 83: return offset >= 44 && offset <= 52 && !(offset & 1); /* Compressor */
    default: return false;
    }
}

static unsigned fmpm_find_effect(const uint8_t *settings, const uint8_t *fixed, const uint8_t *offsets, unsigned size,
                                 const uint8_t *table, unsigned rows, unsigned edited_type)
{
    for (; *fixed != 255; fixed += 2)
        if (!fmpm_effect_parameter_matches(settings, fixed[0], fixed[1], edited_type))
            return 0;
    for (unsigned row = 0; row < rows; ++row, table += size + 1) {
        unsigned i = 0;
        while (i < size && fmpm_effect_parameter_matches(settings, offsets[i], table[i], edited_type))
            ++i;
        if (i == size)
            return table[i];
    }
    return 0;
}

#define FMPM_FIND_EFFECT_CONTROLS(effects, name, edit) \
    fmpm_find_effect((effects), name##_fixed, name##_offsets, sizeof(name##_offsets), \
                     name[0], sizeof(name) / sizeof(name[0]), edit)
#define FMPM_FIND_EFFECT(effects, name) FMPM_FIND_EFFECT_CONTROLS(effects, name, false)
#define FMPM_FIND_EDITED_VARIATION(effects) FMPM_FIND_EFFECT_CONTROLS(effects, custom_delay_lookup, (effects)[41])

static void fmpm_restart_effects(void);

static void fmpm_resolve_effects(const uint8_t *settings)
{
    if (!fmpm_effect_parameters_dirty)
        return;
    unsigned profile = fmpm_capture_profile(settings);
    const struct fmpm_captured_effects *capture = profile ? &captured_effects[captured_profiles[profile - 1][4] - 1] : NULL;
    if (capture != fmpm_effect_capture) {
        fmpm_effect_capture = capture;
        fmpm_restart_effects();
    }
    fmpm_effect_parameters_dirty = false;
}

#include "internal_voice.h"

#include "memory.h"

/* Native Table 11 positions mapped to the saved VLFM1 overlay. The H8
 * recall tables at 0xCCFCC–0xCD06E disambiguate the packed part ordering. */
#define COMMON(i) (offsetof(struct fmpm_internal_voice, common) + (i))
#define OVERRIDE(field, i) (offsetof(struct fmpm_internal_voice, overrides.field) + (i))
static const uint16_t native_offsets[] = {
    COMMON(0x00), COMMON(0x01), COMMON(0x02), COMMON(0x03),
    COMMON(0x04), COMMON(0x05), COMMON(0x06), COMMON(0x07),
    COMMON(0x09), COMMON(0x0a), COMMON(0x0b), COMMON(0x0c),
    COMMON(0x0d),
    COMMON(0x0f), COMMON(0x10), COMMON(0x11), COMMON(0x12),
    COMMON(0x13), COMMON(0x14), COMMON(0x15), COMMON(0x16),
    COMMON(0x17), COMMON(0x18), COMMON(0x19), COMMON(0x1a),
    COMMON(0x1b), COMMON(0x1c), OVERRIDE(tone, 0), OVERRIDE(tone, 1),
    OVERRIDE(tone, 2), OVERRIDE(tone, 3), OVERRIDE(tone, 4), OVERRIDE(tone, 5),
    OVERRIDE(tone, 6), OVERRIDE(tone, 7), COMMON(0x20), COMMON(0x21),
    COMMON(0x22), COMMON(0x25), COMMON(0x34), COMMON(0x36),
    COMMON(0x38), COMMON(0x3a), COMMON(0x3b), COMMON(0x3c),
    COMMON(0x3e), COMMON(0x3f), OVERRIDE(pitch, 0), OVERRIDE(pitch, 1),
    OVERRIDE(pitch, 2), OVERRIDE(pitch, 3), COMMON(0x40), OVERRIDE(eq, 0),
    OVERRIDE(eq, 1), OVERRIDE(eq, 2),
    OVERRIDE(misc, 20), OVERRIDE(misc, 21), OVERRIDE(misc, 22), OVERRIDE(misc, 23),
    offsetof(struct fmpm_internal_voice, bank), offsetof(struct fmpm_internal_voice, program),
    COMMON(0x41), COMMON(0x42), COMMON(0x43), COMMON(0x44),
    COMMON(0x45), COMMON(0x46), COMMON(0x47), COMMON(0x4d),
    COMMON(0x4e), COMMON(0x55), COMMON(0x56), COMMON(0x57),
    COMMON(0x58), COMMON(0x59), COMMON(0x5a), COMMON(0x61),
    COMMON(0x62), COMMON(0x63), COMMON(0x6a), COMMON(0x6b),
    COMMON(0x6c), COMMON(0x6d), COMMON(0x6e), COMMON(0x6f),
    COMMON(0x70), COMMON(0x71), COMMON(0x72), COMMON(0x73),
    COMMON(0x74), COMMON(0x75), COMMON(0x7e), COMMON(0x7f),
    COMMON(0x80), COMMON(0x81), COMMON(0x82), COMMON(0x83),
    COMMON(0x84), COMMON(0x85), COMMON(0x86), COMMON(0x87),
    COMMON(0x8e), COMMON(0x8f), COMMON(0x90), COMMON(0x91),
    COMMON(0x92), COMMON(0x93), COMMON(0x94), COMMON(0x99),
    COMMON(0x9a), COMMON(0x9b), COMMON(0x9c),
};
#undef COMMON
#undef OVERRIDE
_Static_assert(sizeof(native_offsets) / sizeof(*native_offsets) == FMPM_INTERNAL_NATIVE_CONTROLS,
               "Native Internal wire layout");

void fmpm_internal_factory_read(const uint8_t *bank, unsigned slot, uint8_t *payload)
{
    enum { BITMAP_BYTES = (FMPM_INTERNAL_NATIVE_BYTES + 7) / 8 };
    const uint8_t *index = bank + FMPM_INTERNAL_NATIVE_BYTES;
    unsigned offset = index[2 * slot] | (unsigned)index[2 * slot + 1] << 8;
    const uint8_t *bitmap = index + 2 * FMPM_INTERNAL_SLOTS + offset;
    const uint8_t *values = bitmap + BITMAP_BYTES;
    for (unsigned i = 0; i < FMPM_INTERNAL_NATIVE_BYTES; ++i)
        payload[i] = bitmap[i / 8] & (1u << (i % 8)) ? *values++ : bank[i];
}

bool fmpm_internal_native_valid(const uint8_t *payload)
{
    unsigned bank = payload[FMPM_INTERNAL_NATIVE_REF], program = payload[FMPM_INTERNAL_NATIVE_REF + 1];
    return bank <= FMPM_CUSTOM_BANK && fmpm_internal_reference(bank, program);
}

void fmpm_internal_native_encode(const struct fmpm_internal_voice *voice, uint8_t *payload)
{
    if (voice->version == FMPM_INTERNAL_NATIVE_VERSION) {
        memcpy(payload, voice->common, FMPM_INTERNAL_NATIVE_BYTES);
        return;
    }
    const uint8_t *packed = (const uint8_t *)voice;
    for (unsigned i = 0; i < FMPM_INTERNAL_NATIVE_CONTROLS; ++i)
        payload[i] = packed[native_offsets[i]] & 127;
    for (unsigned i = FMPM_INTERNAL_NATIVE_CONTROLS; i < FMPM_INTERNAL_NATIVE_BYTES; ++i)
        payload[i] = voice->controls[i - FMPM_INTERNAL_NATIVE_CONTROLS + 10] & 127;
}

void fmpm_internal_native_record(struct fmpm_internal_voice *voice, const uint8_t *payload)
{
    memset(voice, 0, sizeof(*voice));
    memcpy(voice->common, payload, FMPM_INTERNAL_NATIVE_BYTES);
    voice->bank = payload[FMPM_INTERNAL_NATIVE_REF];
    voice->program = payload[FMPM_INTERNAL_NATIVE_REF + 1];
    voice->version = FMPM_INTERNAL_NATIVE_VERSION;
}

void fmpm_internal_materialize(struct fmpm_internal_voice *voice, const struct fmpm_internal_voice *setup,
                              const uint8_t *model, const struct fmpm_preset_tables *tables)
{
    uint8_t payload[FMPM_INTERNAL_NATIVE_BYTES];
    memcpy(payload, setup->common, sizeof(payload));
    memcpy(voice->common, model, sizeof(voice->common));
    memcpy(voice->controls, model + FMPM_PATCH_COMMON_BYTES, sizeof(voice->controls));
    fmpm_voice_overrides_default(&voice->overrides, tables);
    uint8_t *packed = (uint8_t *)voice;
    for (unsigned i = 0; i < FMPM_INTERNAL_NATIVE_CONTROLS; ++i)
        packed[native_offsets[i]] = payload[i];
    memcpy(voice->controls + 10, payload + FMPM_INTERNAL_NATIVE_CONTROLS,
           FMPM_INTERNAL_NATIVE_BYTES - FMPM_INTERNAL_NATIVE_CONTROLS);
    voice->version = FMPM_INTERNAL_VERSION;
}

#ifndef FMPM_INTERNAL_VOICE_H
#define FMPM_INTERNAL_VOICE_H

#include "custom_voice.h"

enum {
    FMPM_INTERNAL_BANK = 4,
    FMPM_INTERNAL_SLOTS = 64,
    FMPM_INTERNAL_GROUP_SIZE = 10,
    FMPM_INTERNAL_GROUPS = (FMPM_INTERNAL_SLOTS + FMPM_INTERNAL_GROUP_SIZE - 1) / FMPM_INTERNAL_GROUP_SIZE,
    FMPM_INTERNAL_CONTROLS = 0x3d,
    FMPM_INTERNAL_VERSION = 1,
    FMPM_INTERNAL_NATIVE_VERSION = 2,
    FMPM_INTERNAL_NATIVE_BYTES = 0xa3,
    FMPM_INTERNAL_NATIVE_REF = 0x3b,
    FMPM_INTERNAL_NATIVE_CONTROLS = 0x70,
    FMPM_INTERNAL_NATIVE_ADDRESS = 0x40,
    FMPM_INTERNAL_NATIVE_FRAME_BYTES = FMPM_INTERNAL_NATIVE_BYTES + 11,
};

struct fmpm_internal_voice {
    uint8_t common[FMPM_PATCH_COMMON_BYTES];
    uint8_t controls[FMPM_INTERNAL_CONTROLS];
    struct fmpm_voice_overrides overrides;
    uint8_t bank, program, version;
};

static inline unsigned fmpm_midi_bank_lsb(unsigned bank)
{
    /* Keep the FM-1's existing panel and librarian bank IDs. */
    return bank == FMPM_INTERNAL_BANK ? 3 : bank == FMPM_WINDLIST_BANK ? 4 : bank;
}

static inline bool fmpm_internal_reference(unsigned bank, unsigned program)
{
    return bank <= 1 ? program < 128 : bank == FMPM_CUSTOM_BANK ? program < FMPM_CUSTOM_SLOTS :
        bank == FMPM_WINDLIST_BANK && program < FMPM_WINDLIST_COUNT;
}

void fmpm_internal_factory_read(const uint8_t *bank, unsigned slot, uint8_t *payload);
bool fmpm_internal_native_valid(const uint8_t *payload);
void fmpm_internal_native_encode(const struct fmpm_internal_voice *voice, uint8_t *payload);
void fmpm_internal_native_record(struct fmpm_internal_voice *voice, const uint8_t *payload);
void fmpm_internal_materialize(struct fmpm_internal_voice *voice, const struct fmpm_internal_voice *setup,
                              const uint8_t *model, const struct fmpm_preset_tables *tables);

#endif

#ifndef FMPM_CUSTOM_VOICE_H
#define FMPM_CUSTOM_VOICE_H

#include "preset.h"

#include <stdbool.h>

enum { FMPM_CUSTOM_BANK = 2, FMPM_CUSTOM_SLOTS = 6 };
enum { FMPM_NATIVE_SYSTEM = 0x00, FMPM_NATIVE_CUSTOM_COMMON = 0x30, FMPM_NATIVE_CUSTOM_ELEMENT = 0x31 };
enum { FMPM_NATIVE_SYSTEM_BYTES = 24, FMPM_XG_SYSTEM_BYTES = 7 };
enum { FMPM_CURRENT_BLOCKS = 15 };
struct fmpm_current_block {
    uint8_t high, mid, low;
    uint16_t offset, bytes;
};
extern const struct fmpm_current_block fmpm_current_blocks[FMPM_CURRENT_BLOCKS];
int fmpm_current_block_index(unsigned model, unsigned high, unsigned mid, unsigned low);
enum { FMPM_CUSTOM_EDIT_BYTES = FMPM_PATCH_BYTES + sizeof(struct fmpm_voice_overrides) };
enum { FMPM_CUSTOM_LEGACY_EDIT_BYTES = FMPM_PATCH_BYTES + FMPM_LEGACY_OVERRIDE_BYTES };

struct fmpm_custom_bulk_reader {
    uint8_t body[8 + FMPM_ELEMENT_BYTES + 1];
    uint16_t used;
    uint8_t sum;
    bool receiving;
};

struct fmpm_custom_block {
    const uint8_t *payload;
    uint8_t device, slot, address, mid, model;
    bool request;
};

struct fmpm_custom_voice {
    uint8_t record[FMPM_CUSTOM_EDIT_BYTES];
    uint8_t device, slot, received;
};

/* Zero-initialize the reader. Returns 1 for a checked bulk block or request,
 * 0 when incomplete or unrelated, or -1 when malformed.
 * The decoded block borrows the reader's buffer until the next byte. */
int fmpm_custom_bulk_feed(struct fmpm_custom_bulk_reader *reader, uint8_t byte,
                          struct fmpm_custom_block *block);

/* Zero-initialize the voice and pass only checked blocks from the reader.
 * Returns 1 for a complete record, 0 while awaiting its partner, and -1 for
 * a different device/slot or conflicting duplicate. Errors preserve the record. */
int fmpm_custom_voice_add(struct fmpm_custom_voice *voice, const struct fmpm_custom_block *block);

#endif

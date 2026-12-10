#ifndef FMPM_CUSTOM_VOICE_H
#define FMPM_CUSTOM_VOICE_H

#include "preset.h"

#include <stdbool.h>

enum { FMPM_CUSTOM_BANK = 2, FMPM_CUSTOM_SLOTS = 6 };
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
    uint8_t device, slot;
    bool element, internal, request;
};

struct fmpm_custom_voice {
    uint8_t record[FMPM_CUSTOM_EDIT_BYTES];
    uint8_t device, slot, received;
};

/* Zero-initialize the reader. Returns 1 for a checked Custom or Internal block (including an
 * Internal request), 0 when incomplete or unrelated, or -1 when malformed.
 * The decoded block borrows the reader's buffer until the next byte. */
int fmpm_custom_bulk_feed(struct fmpm_custom_bulk_reader *reader, uint8_t byte,
                          struct fmpm_custom_block *block);

/* Zero-initialize the voice and pass only checked blocks from the reader.
 * Returns 1 for a complete record, 0 while awaiting its partner, and -1 for
 * a different device/slot or conflicting duplicate. Errors preserve the record. */
int fmpm_custom_voice_add(struct fmpm_custom_voice *voice, const struct fmpm_custom_block *block);

#endif

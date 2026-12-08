#ifndef FMPM_PATCH_BANK_H
#define FMPM_PATCH_BANK_H

#include <stddef.h>
#include <stdint.h>

#ifndef FMPM_PATCH_GROUP_COUNT
#define FMPM_PATCH_GROUP_COUNT 8
#endif
#ifndef FMPM_WINDLIST_COUNT
#define FMPM_WINDLIST_COUNT 0
#endif
#ifdef FMPM_PATCH_ZX0
_Static_assert(FMPM_PATCH_GROUP_COUNT == 1 || FMPM_PATCH_GROUP_COUNT == 2 ||
               FMPM_PATCH_GROUP_COUNT == 4 || FMPM_PATCH_GROUP_COUNT == 8,
               "Unsupported ZX0 group size");
#else
_Static_assert(FMPM_PATCH_GROUP_COUNT == 4 || FMPM_PATCH_GROUP_COUNT == 8,
               "Unsupported LZ4 group size");
#endif

enum {
    FMPM_PATCH_COUNT = 256,
    FMPM_WINDLIST_BANK = 3,
    FMPM_PATCH_BYTES = 0x60e,
    FMPM_PATCH_GROUP_BYTES = FMPM_PATCH_GROUP_COUNT * FMPM_PATCH_BYTES
};

#if FMPM_PATCH_GROUP_COUNT == 1
typedef uint16_t fmpm_patch_group;
#else
typedef uint8_t fmpm_patch_group;
#endif

struct fmpm_patch_cache {
    uint8_t data[FMPM_PATCH_GROUP_BYTES];
    fmpm_patch_group group; /* Zero when empty, otherwise the one-based group number. */
#ifdef FMPM_PATCH_ZX0
    uint8_t restored; /* Each selected record is restored in place once. */
#endif
};

/* Read one original VL70-m record from the generated factory bank.
 * Returns a record within scratch, valid until scratch is reused, or NULL
 * if the index or compressed data is invalid. The bank is read-only. */
const uint8_t *fmpm_patch_read(const uint8_t *bank_data, size_t bank_size,
                             unsigned bank, unsigned program,
                             uint8_t scratch[FMPM_PATCH_GROUP_BYTES]);

/* Start with group zero and dedicate the cache to one immutable bank. */
const uint8_t *fmpm_patch_read_cached(const uint8_t *bank_data, size_t bank_size,
                                    unsigned bank, unsigned program, struct fmpm_patch_cache *cache);

#endif

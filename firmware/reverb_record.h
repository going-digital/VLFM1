#ifndef FMPM_REVERB_RECORD_H
#define FMPM_REVERB_RECORD_H

#include "reverb.h"

struct fmpm_reverb_record_group {
    uint16_t bit;
    uint8_t width, end;
};

struct fmpm_reverb_record_field {
    uint16_t dictionary;
    uint8_t word;
};

/* Expand an immutable, build-verified row into the original little-endian
 * capture. Each group supplies one index to all of its fields. */
void fmpm_reverb_expand_record(uint8_t record[FMPM_REVERB_RECORD_BYTES], const uint8_t *row,
                               const struct fmpm_reverb_record_group *groups, unsigned group_count,
                               const struct fmpm_reverb_record_field *fields, const uint16_t *dictionary);

#endif

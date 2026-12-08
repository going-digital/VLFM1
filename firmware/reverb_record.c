#include "reverb_record.h"

void fmpm_reverb_expand_record(uint8_t record[FMPM_REVERB_RECORD_BYTES], const uint8_t *row,
                               const struct fmpm_reverb_record_group *groups, unsigned group_count,
                               const struct fmpm_reverb_record_field *fields, const uint16_t *dictionary)
{
    unsigned field = 0;
    for (unsigned group = 0; group < group_count; ++group) {
        unsigned bit = groups[group].bit;
        unsigned width = groups[group].width;
        unsigned index = 0;
        if (width) {
            unsigned byte = bit >> 3;
            unsigned shift = bit & 7;
            unsigned packed = row[byte];
            if (shift + width > 8)
                packed |= (unsigned)row[byte + 1] << 8;
            index = (packed >> shift) & ((1u << width) - 1);
        }
        for (; field < groups[group].end; ++field) {
            unsigned position = 2u * fields[field].word;
            uint16_t value = dictionary[fields[field].dictionary + index];
            record[position] = (uint8_t)value;
            record[position + 1] = (uint8_t)(value >> 8);
        }
    }
}

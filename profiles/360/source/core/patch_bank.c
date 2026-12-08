#include "patch_bank.h"

enum {
    BLOCK_COUNT = FMPM_PATCH_COUNT / FMPM_PATCH_GROUP_COUNT,
    INDEX_BYTES = 4 * (BLOCK_COUNT + 1)
};

static uint32_t patch_offset(const uint8_t *entry)
{
    return (uint32_t)entry[0] | ((uint32_t)entry[1] << 8)
         | ((uint32_t)entry[2] << 16) | ((uint32_t)entry[3] << 24);
}

static int patch_length(const uint8_t **input, const uint8_t *end,
                        size_t length, size_t capacity)
{
    if (length == 15) {
        unsigned extra;
        do {
            if (*input == end)
                return -1;
            extra = *(*input)++;
            length += extra;
            if (length > capacity)
                return -1;
        } while (extra == 255);
    }
    return length <= capacity ? (int)length : -1;
}

static int patch_decode(const uint8_t *input, const uint8_t *end,
                        uint8_t group[FMPM_PATCH_GROUP_BYTES])
{
    uint8_t *output = group;
    const uint8_t *limit = group + FMPM_PATCH_GROUP_BYTES;
    while (input != end) {
        unsigned token = *input++;
        int literals = patch_length(&input, end, token >> 4, (size_t)(limit - output));
        if (literals < 0 || (size_t)literals > (size_t)(end - input))
            return -1;
        while (literals-- > 0)
            *output++ = *input++;

        if (input == end)
            return output == limit ? 0 : -1;
        if (end - input < 2 || limit - output < 4)
            return -1;

        size_t distance = (size_t)input[0] | ((size_t)input[1] << 8);
        input += 2;
        if (distance == 0 || distance > (size_t)(output - group))
            return -1;
        int match = patch_length(&input, end, token & 15, (size_t)(limit - output) - 4);
        if (match < 0)
            return -1;

        /* LZ4 matches always copy at least four bytes, in order for overlaps. */
        const uint8_t *source = output - distance;
        output[0] = source[0];
        output[1] = source[1];
        output[2] = source[2];
        output[3] = source[3];
        output += 4;
        source += 4;
        while (match-- > 0)
            *output++ = *source++;
    }
    return -1;
}

static const uint8_t *read_patch(const uint8_t *bank_data, size_t bank_size,
                                 unsigned bank, unsigned program, uint8_t *scratch, uint8_t *cached_group)
{
    if (bank > 1 || program > 127 || bank_size < INDEX_BYTES)
        return NULL;

    size_t payload_size = bank_size - INDEX_BYTES;
    if (patch_offset(bank_data) != 0 ||
        patch_offset(bank_data + 4 * BLOCK_COUNT) != payload_size)
        return NULL;

    unsigned slot = bank * 128 + program;
    unsigned block = slot / FMPM_PATCH_GROUP_COUNT;
    uint8_t *record = scratch + (slot % FMPM_PATCH_GROUP_COUNT) * FMPM_PATCH_BYTES;
    if (cached_group && *cached_group == block + 1)
        return record;
    uint32_t start = patch_offset(bank_data + 4 * block);
    uint32_t end = patch_offset(bank_data + 4 * (block + 1));
    if (start >= end || end > payload_size)
        return NULL;

    const uint8_t *payload = bank_data + INDEX_BYTES;
    if (cached_group)
        *cached_group = 0;
    if (patch_decode(payload + start, payload + end, scratch) != 0)
        return NULL;
    if (cached_group)
        *cached_group = (uint8_t)(block + 1);
    return record;
}

const uint8_t *fmpm_patch_read(const uint8_t *bank_data, size_t bank_size,
                             unsigned bank, unsigned program, uint8_t scratch[FMPM_PATCH_GROUP_BYTES])
{
    return read_patch(bank_data, bank_size, bank, program, scratch, NULL);
}

const uint8_t *fmpm_patch_read_cached(const uint8_t *bank_data, size_t bank_size,
                                    unsigned bank, unsigned program, struct fmpm_patch_cache *cache)
{
    return read_patch(bank_data, bank_size, bank, program, cache->data, &cache->group);
}

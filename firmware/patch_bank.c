#include "patch_bank.h"

enum {
    BLOCK_COUNT = (FMPM_PATCH_COUNT + FMPM_WINDLIST_COUNT + FMPM_PATCH_GROUP_COUNT - 1) / FMPM_PATCH_GROUP_COUNT,
    INDEX_BYTES = 4 * (BLOCK_COUNT + 1)
};

static uint32_t patch_offset(const uint8_t *entry)
{
    return (uint32_t)entry[0] | ((uint32_t)entry[1] << 8)
         | ((uint32_t)entry[2] << 16) | ((uint32_t)entry[3] << 24);
}

#ifdef FMPM_PATCH_ZX0
#include "patch_zx0.inc"
#else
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
#endif

static const uint8_t *read_patch(const uint8_t *bank_data, size_t bank_size,
                                 unsigned bank, unsigned program, uint8_t *scratch, fmpm_patch_group *cached_group,
                                 uint8_t *restored)
{
    unsigned slot;
    if (bank <= 1 && program < 128)
        slot = bank * 128 + program;
#if FMPM_WINDLIST_COUNT
    else if (bank == FMPM_WINDLIST_BANK && program < FMPM_WINDLIST_COUNT)
        slot = FMPM_PATCH_COUNT + program;
#endif
    else
        return NULL;
    if (bank_size < INDEX_BYTES)
        return NULL;

    size_t payload_size = bank_size - INDEX_BYTES;
    if (patch_offset(bank_data) != 0 ||
        patch_offset(bank_data + 4 * BLOCK_COUNT) != payload_size)
        return NULL;

    unsigned block = slot / FMPM_PATCH_GROUP_COUNT;
    unsigned local = slot % FMPM_PATCH_GROUP_COUNT;
    uint8_t *record = scratch + local * FMPM_PATCH_BYTES;
    if (!cached_group || *cached_group != block + 1) {
        uint32_t start = patch_offset(bank_data + 4 * block);
        uint32_t end = patch_offset(bank_data + 4 * (block + 1));
        if (start >= end || end > payload_size)
            return NULL;

        const uint8_t *payload = bank_data + INDEX_BYTES;
        if (cached_group)
            *cached_group = 0;
#ifdef FMPM_PATCH_ZX0
        if (restored)
            *restored = 0;
        unsigned remaining = FMPM_PATCH_COUNT + FMPM_WINDLIST_COUNT - block * FMPM_PATCH_GROUP_COUNT;
        unsigned count = remaining < FMPM_PATCH_GROUP_COUNT ? remaining : FMPM_PATCH_GROUP_COUNT;
        if (!patch_zx0(payload + start, payload + end, scratch, count * FMPM_PATCH_BYTES))
#else
        if (patch_decode(payload + start, payload + end, scratch) != 0)
#endif
            return NULL;
        if (cached_group)
            *cached_group = (fmpm_patch_group)(block + 1);
    }
#ifdef FMPM_PATCH_ZX0
    unsigned mask = 1u << local;
    if (!restored || !(*restored & mask)) {
        patch_restore(record);
        if (restored)
            *restored |= (uint8_t)mask;
    }
#else
    (void)restored;
#endif
    return record;
}

const uint8_t *fmpm_patch_read(const uint8_t *bank_data, size_t bank_size,
                             unsigned bank, unsigned program, uint8_t scratch[FMPM_PATCH_GROUP_BYTES])
{
    return read_patch(bank_data, bank_size, bank, program, scratch, NULL, NULL);
}

const uint8_t *fmpm_patch_read_cached(const uint8_t *bank_data, size_t bank_size,
                                    unsigned bank, unsigned program, struct fmpm_patch_cache *cache)
{
    return read_patch(bank_data, bank_size, bank, program, cache->data, &cache->group,
#ifdef FMPM_PATCH_ZX0
                      &cache->restored);
#else
                      NULL);
#endif
}

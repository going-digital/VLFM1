#include "internal_voice.h"

#include "memory.h"

enum { COMMON_BYTES = FMPM_PATCH_BYTES - FMPM_ELEMENT_BYTES, HEADER_BYTES = 8 };

#define CURRENT_BLOCK(high, mid, low, member, start, size) \
    {high, mid, low, offsetof(struct fmpm_preset, member) + start, size}
const struct fmpm_current_block fmpm_current_blocks[FMPM_CURRENT_BLOCKS] = {
    CURRENT_BLOCK(0x10, 0, 0, header, 0, 15),
    CURRENT_BLOCK(0x08, 0, 0, part, 0, 41),
    CURRENT_BLOCK(0x08, 0, 0x30, part, 41, 63),
    CURRENT_BLOCK(0x08, 0, 0x70, part, 104, 4),
    CURRENT_BLOCK(0x09, 0, 0, extra, 0, 23),
    CURRENT_BLOCK(0x09, 0, 0x17, extra, 23, 6),
    CURRENT_BLOCK(0x02, 1, 0, effects, 0, 14),
    CURRENT_BLOCK(0x02, 1, 0x10, effects, 14, 6),
    CURRENT_BLOCK(0x02, 1, 0x20, effects, 20, 15),
    CURRENT_BLOCK(0x02, 1, 0x30, effects, 35, 6),
    CURRENT_BLOCK(0x02, 1, 0x40, effects, 41, 33),
    CURRENT_BLOCK(0x02, 1, 0x70, effects, 74, 6),
    CURRENT_BLOCK(0x03, 0, 0, effects, 80, 18),
    CURRENT_BLOCK(0x03, 0, 0x20, effects, 98, 6),
    CURRENT_BLOCK(0x20, 0, 0, element, 0, FMPM_ELEMENT_BYTES),
};
#undef CURRENT_BLOCK

int fmpm_current_block_index(unsigned model, unsigned high, unsigned mid, unsigned low)
{
    if (model == 0x57) {
        for (unsigned i = 0; i < FMPM_CURRENT_BLOCKS; ++i) {
            const struct fmpm_current_block *block = &fmpm_current_blocks[i];
            if (high == block->high && mid == block->mid && low == block->low)
                return (int)i;
        }
    }
    return -1;
}

static unsigned block_size(unsigned model, unsigned address, unsigned mid, unsigned slot)
{
    if (address < FMPM_NATIVE_CUSTOM_COMMON) {
        int current = fmpm_current_block_index(model, address, mid, slot);
        if (current >= 0)
            return fmpm_current_blocks[current].bytes;
    }
    if (mid != 0)
        return 0;
    if (address == FMPM_NATIVE_SYSTEM && slot == 0)
        return model == 0x57 ? FMPM_NATIVE_SYSTEM_BYTES : model == 0x4c ? FMPM_XG_SYSTEM_BYTES : 0;
    if (model != 0x57)
        return 0;
    if (address == FMPM_INTERNAL_NATIVE_ADDRESS && slot < FMPM_INTERNAL_SLOTS)
        return FMPM_INTERNAL_NATIVE_BYTES;
    if (slot < FMPM_CUSTOM_SLOTS) {
        if (address == FMPM_NATIVE_CUSTOM_COMMON)
            return COMMON_BYTES;
        if (address == FMPM_NATIVE_CUSTOM_ELEMENT)
            return FMPM_ELEMENT_BYTES;
    }
    return 0;
}

static bool bulk_header(const struct fmpm_custom_bulk_reader *reader)
{
    const uint8_t *body = reader->body;
    return reader->used >= 6 && body[0] == 0x43 && body[1] < 16 &&
           ((reader->used >= HEADER_BYTES && fmpm_current_block_index(body[2], body[5], body[6], body[7]) >= 0) ||
            (body[5] == FMPM_NATIVE_SYSTEM && (body[2] == 0x57 || body[2] == 0x4c)) ||
            (body[2] == 0x57 && (body[5] == FMPM_NATIVE_CUSTOM_COMMON ||
             body[5] == FMPM_NATIVE_CUSTOM_ELEMENT || body[5] == FMPM_INTERNAL_NATIVE_ADDRESS)));
}

static int decode_block(const struct fmpm_custom_bulk_reader *reader, struct fmpm_custom_block *block)
{
    const uint8_t *body = reader->body;
    if (reader->used == 6 && body[0] == 0x43 && (body[1] & 0xf0) == 0x20 &&
        block_size(body[2], body[3], body[4], body[5])) {
        *block = (struct fmpm_custom_block){
            .device = body[1] & 15, .slot = body[5], .address = body[3], .mid = body[4], .model = body[2], .request = true,
        };
        return 1;
    }
    if (!bulk_header(reader))
        return 0;
    if (reader->used < HEADER_BYTES)
        return -1;
    unsigned size = block_size(body[2], body[5], body[6], body[7]);
    if (!size || (reader->sum & 127u) != 0 || reader->used != HEADER_BYTES + size + 1 ||
        128u * body[3] + body[4] != size)
        return -1;
    *block = (struct fmpm_custom_block){
        .payload = body + HEADER_BYTES, .device = body[1], .slot = body[7], .address = body[5], .mid = body[6], .model = body[2],
    };
    return 1;
}

int fmpm_custom_bulk_feed(struct fmpm_custom_bulk_reader *reader, uint8_t byte,
                          struct fmpm_custom_block *block)
{
    if (byte >= 0xf8)
        return 0;
    if (byte == 0xf0) {
        bool interrupted = reader->receiving && bulk_header(reader);
        reader->used = 0;
        reader->sum = 0;
        reader->receiving = true;
        return interrupted ? -1 : 0;
    }
    if (!reader->receiving)
        return 0;
    if (byte == 0xf7) {
        reader->receiving = false;
        return decode_block(reader, block);
    }
    if (byte >= 0x80 || reader->used == sizeof(reader->body)) {
        reader->receiving = false;
        return bulk_header(reader) ? -1 : 0;
    }
    if (reader->used >= 3)
        reader->sum += byte;
    reader->body[reader->used++] = byte;
    return 0;
}

int fmpm_custom_voice_add(struct fmpm_custom_voice *voice, const struct fmpm_custom_block *block)
{
    enum { COMMON = 1, ELEMENT = 2, COMPLETE = COMMON | ELEMENT };
    if (block->request || (block->address != FMPM_NATIVE_CUSTOM_COMMON && block->address != FMPM_NATIVE_CUSTOM_ELEMENT))
        return -1;
    bool element = block->address == FMPM_NATIVE_CUSTOM_ELEMENT;
    unsigned bit = element ? ELEMENT : COMMON;
    unsigned size = element ? FMPM_ELEMENT_BYTES : COMMON_BYTES;
    uint8_t *destination = voice->record + (element ? COMMON_BYTES : 0);
    if (voice->received == 0) {
        voice->slot = block->slot;
        voice->device = block->device;
    } else if (voice->slot != block->slot || voice->device != block->device) {
        return -1;
    }
    if (voice->received & bit) {
        if (memcmp(destination, block->payload, size) != 0)
            return -1;
    } else {
        memcpy(destination, block->payload, size);
        voice->received |= (uint8_t)bit;
    }
    return voice->received == COMPLETE;
}

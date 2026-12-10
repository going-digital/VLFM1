#include "internal_voice.h"

#include "memory.h"

enum { COMMON_BYTES = FMPM_PATCH_BYTES - FMPM_ELEMENT_BYTES, HEADER_BYTES = 8 };

static bool bulk_header(const struct fmpm_custom_bulk_reader *reader)
{
    const uint8_t *body = reader->body;
    return reader->used >= 6 && body[0] == 0x43 && body[1] < 16 && body[2] == 0x57 &&
           (body[5] == 0x30 || body[5] == 0x31 || body[5] == FMPM_INTERNAL_NATIVE_ADDRESS);
}

static int decode_block(const struct fmpm_custom_bulk_reader *reader, struct fmpm_custom_block *block)
{
    const uint8_t *body = reader->body;
    if (reader->used == 6 && body[0] == 0x43 && (body[1] & 0xf0) == 0x20 && body[2] == 0x57 &&
        body[3] == FMPM_INTERNAL_NATIVE_ADDRESS && body[4] == 0 && body[5] < FMPM_INTERNAL_SLOTS) {
        *block = (struct fmpm_custom_block){
            .device = body[1] & 15, .slot = body[5], .internal = true, .request = true,
        };
        return 1;
    }
    if (!bulk_header(reader))
        return 0;
    bool internal = body[5] == FMPM_INTERNAL_NATIVE_ADDRESS;
    bool element = body[5] == 0x31;
    unsigned size = element ? FMPM_ELEMENT_BYTES : COMMON_BYTES;
    if ((reader->sum & 127u) != 0 || reader->used != HEADER_BYTES + size + 1 ||
        128u * body[3] + body[4] != size ||
        body[6] != 0 || body[7] >= (internal ? FMPM_INTERNAL_SLOTS : FMPM_CUSTOM_SLOTS))
        return -1;
    *block = (struct fmpm_custom_block){
        .payload = body + HEADER_BYTES, .device = body[1], .slot = body[7], .element = element, .internal = internal,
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
    unsigned bit = block->element ? ELEMENT : COMMON;
    unsigned size = block->element ? FMPM_ELEMENT_BYTES : COMMON_BYTES;
    uint8_t *destination = voice->record + (block->element ? COMMON_BYTES : 0);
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

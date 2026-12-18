/* Native bulk data arrives through app_sysex_byte, including frames longer
 * than the platform's whole-message receive buffer. */
int app_sysex(const uint8_t *frame, uint32_t length)
{
    (void)frame;
    (void)length;
    return 0;
}

/* USB delivers frames in the IRQ. The main loop owns flash and bulk replies. */
enum { FMPM_INTERNAL_QUEUE_SIZE = 8, FMPM_BULK_REPLY_MS = 200 };
static struct fmpm_internal_message {
    uint8_t slot, device, address, mid, model;
    bool request;
    uint32_t queued_at;
    uint8_t payload[FMPM_INTERNAL_NATIVE_BYTES];
} fmpm_internal_queue[FMPM_INTERNAL_QUEUE_SIZE];
static volatile uint8_t fmpm_internal_head, fmpm_internal_tail;
static PLAT_POOL uint8_t fmpm_bulk_reply[FMPM_ELEMENT_BYTES + 11];
static unsigned fmpm_bulk_length, fmpm_bulk_sent;
static uint32_t fmpm_bulk_session;
enum { FMPM_DUMP_SYSTEM, FMPM_DUMP_CURRENT, FMPM_DUMP_CUSTOM, FMPM_DUMP_INTERNAL, FMPM_DUMP_TYPES };
static const uint16_t fmpm_dump_intervals[] = {50, 100, 150, 200, 300};
static struct {
    struct fmpm_internal_message message;
    uint32_t at, session;
    uint8_t scope, next, count, device;
    bool streaming, incomplete;
} fmpm_panel_dump;

static unsigned fmpm_system_bytes(unsigned model)
{
    return model == 0x57 ? FMPM_NATIVE_SYSTEM_BYTES : FMPM_XG_SYSTEM_BYTES;
}

static void fmpm_internal_enqueue(const struct fmpm_custom_block *block)
{
    if (block->address == FMPM_INTERNAL_NATIVE_ADDRESS && !block->request && !fmpm_internal_native_valid(block->payload))
        return;
    uint8_t head = fmpm_internal_head;
    if ((uint8_t)(head - fmpm_internal_tail) == FMPM_INTERNAL_QUEUE_SIZE)
        return;
    struct fmpm_internal_message *message = &fmpm_internal_queue[head % FMPM_INTERNAL_QUEUE_SIZE];
    message->slot = block->slot;
    message->device = block->device;
    message->address = block->address;
    message->mid = block->mid;
    message->model = block->model;
    message->request = block->request;
    message->queued_at = plat_ms();
    if (!block->request) {
        unsigned bytes = block->address == FMPM_NATIVE_SYSTEM ? fmpm_system_bytes(block->model) : FMPM_INTERNAL_NATIVE_BYTES;
        memcpy(message->payload, block->payload, bytes);
    }
    fmpm_internal_head = head + 1u;
}

static void fmpm_system_dump(uint8_t *payload)
{
    uint32_t lock = plat_lock();
    struct fmpm_panel_requests setup = fmpm_requests;
    plat_unlock(lock);
    const struct fmpm_controller_setup *ctl = &setup.controller;
    unsigned tune = (unsigned)(ctl->master_tuning + 1024);
    payload[0] = 0;
    payload[1] = (uint8_t)(tune >> 8);
    payload[2] = (uint8_t)((tune >> 4) & 15);
    payload[3] = (uint8_t)(tune & 15);
    payload[4] = ctl->master_volume;
    payload[5] = 0;
    payload[6] = (uint8_t)(ctl->system_transpose + 64);
    payload[7] = ctl->dump_interval;
    payload[8] = 0;
    payload[9] = ctl->transmit_channel;
    payload[10] = setup.channel < FMPM_MIDI_ALL ? (uint8_t)setup.channel : FMPM_MIDI_ALL;
    payload[11] = setup.breath_input == FMPM_BREATH_CC11;
    payload[12] = (uint8_t)(setup.breath_curve + 64);
    payload[13] = ctl->lip_lock;
    payload[14] = ctl->breath_lock;
    payload[15] = setup.wx_expand;
    memcpy(payload + 16, ctl, 8);
}

static void fmpm_receive_system(const uint8_t *payload, unsigned model)
{
    bool native = model == 0x57;
    if (payload[0] != 0 || payload[1] > 7 || payload[2] > 15 || payload[3] > 15 ||
        payload[6] < 40 || payload[6] > 88)
        return;
    if (native && (payload[7] > 4 || payload[9] >= FMPM_MIDI_ALL || payload[10] > FMPM_MIDI_ALL ||
        payload[11] > 1 || payload[12] < 48 || payload[12] > 80 || payload[13] > 1 ||
        payload[14] > 1 || payload[15] > 1 || payload[16] > FMPM_BREATH_TOUCH))
        return;
    uint32_t lock = plat_lock();
    struct fmpm_controller_setup ctl = fmpm_requests.controller;
    ctl.master_tuning = (int16_t)(payload[1] * 256 + payload[2] * 16 + payload[3] - 1024);
    ctl.master_volume = payload[4];
    ctl.system_transpose = (int8_t)(payload[6] - 64);
    if (native) {
        ctl.dump_interval = payload[7];
        ctl.transmit_channel = payload[9];
        fmpm_ui.channel = fmpm_requests.channel = payload[10];
        fmpm_ui.breath_input = fmpm_requests.breath_input = payload[11] ? FMPM_BREATH_CC11 : FMPM_BREATH_CC2;
        fmpm_ui.breath_curve = fmpm_requests.breath_curve = payload[12] - 64;
        ctl.lip_lock = payload[13];
        ctl.breath_lock = payload[14];
        fmpm_ui.wx_expand = fmpm_requests.wx_expand = payload[15] != 0;
        memcpy(&ctl, payload + 16, 8);
    }
    fmpm_ui.controller = fmpm_requests.controller = ctl;
    fmpm_ui.save_result = FMPM_SAVE_READY;
    fmpm_ui.redraw = true;
    plat_unlock(lock);
}

static unsigned fmpm_custom_dump(const struct fmpm_internal_message *message, uint8_t *payload)
{
    unsigned slot = message->slot;
    unsigned offset = message->address == FMPM_NATIVE_CUSTOM_ELEMENT ? FMPM_PATCH_COMMON_BYTES : 0;
    unsigned bytes = offset ? FMPM_ELEMENT_BYTES : FMPM_PATCH_COMMON_BYTES;
    const uint8_t *record = fmpm_custom_slots[slot];
    if (record) {
        memcpy(payload, record + offset, bytes);
    } else if (fmpm_voice.performance.internal_factory) {
        /* Borrow the preset decoder while its audio owner is stopped. The
         * reply then streams from its own buffer, independent of recalls. */
        uint32_t lock = plat_lock();
        record = fmpm_performance_voice_record(&fmpm_voice.performance, 0, fmpm_factory_custom_program(slot), NULL);
        if (record)
            memcpy(payload, record + offset, bytes);
        plat_unlock(lock);
    }
    return record ? bytes : 0;
}

static unsigned fmpm_prepare_bulk_reply(const struct fmpm_internal_message *message)
{
    uint8_t *frame = fmpm_bulk_reply, *payload = frame + 9;
    unsigned bytes;
    if (message->address == FMPM_INTERNAL_NATIVE_ADDRESS) {
        struct fmpm_internal_voice factory;
        const struct fmpm_internal_voice *voice =
            fmpm_performance_internal(&fmpm_voice.performance, message->slot, &factory);
        if (!voice || voice->bank > FMPM_CUSTOM_BANK)
            return 0;
        fmpm_internal_native_encode(voice, payload);
        bytes = FMPM_INTERNAL_NATIVE_BYTES;
    } else if (message->address == FMPM_NATIVE_SYSTEM) {
        fmpm_system_dump(payload);
        bytes = fmpm_system_bytes(message->model);
    } else if (message->address < FMPM_NATIVE_CUSTOM_COMMON) {
        int index = fmpm_current_block_index(message->model, message->address, message->mid, message->slot);
        if (index < 0)
            return 0;
        const struct fmpm_current_block *section = &fmpm_current_blocks[index];
        bytes = section->bytes;
        uint32_t lock = plat_lock();
        bool panel = message == &fmpm_panel_dump.message;
        const struct fmpm_preset *preset = panel ? &fmpm_current_draft : &fmpm_voice.performance.preset;
        memcpy(payload, (const uint8_t *)preset + section->offset, bytes);
        if (!panel && message->address == 0x08 && message->slot == 0)
            payload[4] = fmpm_audio.channel < FMPM_MIDI_ALL ? fmpm_audio.channel : 127;
        plat_unlock(lock);
    } else {
        bytes = fmpm_custom_dump(message, payload);
        if (!bytes)
            return 0;
    }
    const uint8_t header[] = {0xf0, 0x43, message->device, message->model, bytes >> 7, bytes & 127,
                              message->address, message->mid, message->slot};
    memcpy(frame, header, sizeof(header));
    unsigned sum = 0;
    for (unsigned i = 4; i < 9 + bytes; ++i) {
        if (frame[i] & 0x80)
            return 0;
        sum += frame[i];
    }
    frame[9 + bytes] = (uint8_t)(-sum & 127u);
    frame[10 + bytes] = 0xf7;
    return bytes + 11;
}

static bool fmpm_send_bulk_reply(const struct fmpm_internal_message *message)
{
    if (!fmpm_bulk_length)
        fmpm_bulk_length = fmpm_prepare_bulk_reply(message);
    if (!fmpm_bulk_length) {
        if (message == &fmpm_panel_dump.message)
            fmpm_panel_dump.incomplete = true;
        return true;
    }
    if (plat_ms() - message->queued_at >= FMPM_BULK_REPLY_MS ||
        (fmpm_bulk_sent && fmpm_bulk_session != plat_usb_session())) {
        if (fmpm_bulk_sent)
            plat_sysex_end();
        if (message == &fmpm_panel_dump.message)
            fmpm_panel_dump.incomplete = true;
    } else if (fmpm_bulk_length > 192) {
        /* Leave room for the stream's partial USB packet and leave the
         * remainder to a later main-loop pass. */
        unsigned queued = plat_sysex_queued();
        if (queued > 192)
            return false;
        if (!fmpm_bulk_sent) {
            if (plat_sysex_begin() != 0)
                return false;
            fmpm_bulk_session = plat_usb_session();
        }
        unsigned count = fmpm_bulk_length - fmpm_bulk_sent;
        if (count > 336 - queued)
            count = 336 - queued;
        int sent = plat_sysex_put(fmpm_bulk_reply + fmpm_bulk_sent, count);
        if (!sent) {
            fmpm_bulk_sent += count;
            if (fmpm_bulk_sent < fmpm_bulk_length)
                return false;
        }
        int ended = plat_sysex_end();
        if ((sent || ended) && message == &fmpm_panel_dump.message)
            fmpm_panel_dump.incomplete = true;
    } else {
#ifdef PLAT_HOST
        if (plat_sysex_send(fmpm_bulk_reply, fmpm_bulk_length) != 0)
#else
        if (ann_wire_send(fmpm_bulk_reply, fmpm_bulk_length) != 0)
#endif
            return false;
    }
    fmpm_bulk_length = fmpm_bulk_sent = 0;
    return true;
}

static void fmpm_start_panel_dump(unsigned scope)
{
    static const uint8_t blocks[] = {1, FMPM_CURRENT_BLOCKS, 2 * FMPM_CUSTOM_SLOTS, FMPM_INTERNAL_SLOTS};
    fmpm_panel_dump.session = plat_usb_session();
    if (!fmpm_panel_dump.session) {
        fmpm_ui.save_result = FMPM_SAVE_FAILED;
        return;
    }
    fmpm_panel_dump.next = 0;
    fmpm_panel_dump.count = blocks[scope];
    fmpm_panel_dump.streaming = fmpm_panel_dump.incomplete = false;
    unsigned device = fmpm_ui.controller.device;
    fmpm_panel_dump.device = device == FMPM_MIDI_ALL ? 0 : (uint8_t)device;
    fmpm_panel_dump.at = plat_ms();
    if (scope == FMPM_DUMP_CURRENT) {
        uint32_t lock = plat_lock();
        fmpm_current_exporting = true;
        fmpm_current_received = 0;
        fmpm_current_draft = fmpm_voice.performance.preset;
        fmpm_current_draft.part[4] = fmpm_audio.channel < FMPM_MIDI_ALL ? fmpm_audio.channel : 127;
        plat_unlock(lock);
    }
    fmpm_panel_dump.scope = (uint8_t)(scope + 1);
}

static void fmpm_panel_dump_poll(bool queue_pending)
{
    struct fmpm_internal_message *message = &fmpm_panel_dump.message;
    uint32_t now = plat_ms();
    if (!fmpm_bulk_length) {
        if (queue_pending || (int32_t)(now - fmpm_panel_dump.at) < 0)
            return;
        *message = (struct fmpm_internal_message){.device = fmpm_panel_dump.device, .model = 0x57, .queued_at = now};
        unsigned index = fmpm_panel_dump.next;
        switch (fmpm_panel_dump.scope - 1) {
        case FMPM_DUMP_CURRENT: {
            const struct fmpm_current_block *block = &fmpm_current_blocks[index];
            message->address = block->high;
            message->mid = block->mid;
            message->slot = block->low;
            break;
        }
        case FMPM_DUMP_CUSTOM:
            message->address = (uint8_t)(FMPM_NATIVE_CUSTOM_COMMON + (index & 1));
            message->slot = (uint8_t)(index / 2);
            break;
        case FMPM_DUMP_INTERNAL:
            message->address = FMPM_INTERNAL_NATIVE_ADDRESS;
            message->slot = (uint8_t)index;
            break;
        }
    }
    if (fmpm_panel_dump.session != plat_usb_session() || now - message->queued_at >= FMPM_BULK_REPLY_MS) {
        if (fmpm_bulk_sent)
            plat_sysex_end();
        fmpm_bulk_length = fmpm_bulk_sent = 0;
        fmpm_panel_dump.scope = 0;
        fmpm_ui.save_result = FMPM_SAVE_FAILED;
    } else if (!fmpm_send_bulk_reply(message)) {
        fmpm_panel_dump.streaming = true;
        return;
    } else if (++fmpm_panel_dump.next == fmpm_panel_dump.count) {
        fmpm_panel_dump.scope = 0;
        fmpm_ui.save_result = fmpm_panel_dump.incomplete ? FMPM_SAVE_FAILED : FMPM_SAVE_OK;
    } else {
        fmpm_panel_dump.streaming = false;
        fmpm_panel_dump.at = now + fmpm_dump_intervals[fmpm_ui.controller.dump_interval];
        return;
    }
    fmpm_current_exporting = false;
    fmpm_panel_dump.streaming = false;
    fmpm_ui.redraw = true;
}

static void fmpm_internal_midi(void)
{
    uint8_t tail = fmpm_internal_tail;
    uint32_t lock = plat_lock();
    bool pending = tail != fmpm_internal_head;
    plat_unlock(lock);
    if (fmpm_panel_dump.scope && (!pending || fmpm_panel_dump.streaming)) {
        fmpm_panel_dump_poll(pending);
        return;
    }
    if (!pending)
        return;
    const struct fmpm_internal_message *message = &fmpm_internal_queue[tail % FMPM_INTERNAL_QUEUE_SIZE];
    if (message->request) {
        if (!fmpm_send_bulk_reply(message))
            return;
    } else if (message->address == FMPM_NATIVE_SYSTEM) {
        fmpm_receive_system(message->payload, message->model);
    } else if (fmpm_editor.dest_bank != FMPM_INTERNAL_BANK || fmpm_editor.slot != message->slot ||
               fmpm_editor.phase < VOICE_EDITOR_FIELDS) {
        struct fmpm_internal_voice draft;
        fmpm_internal_native_record(&draft, message->payload);
        bool model_available = draft.bank != FMPM_CUSTOM_BANK || fmpm_custom_model_available(&fmpm_voice.performance, draft.program);
        bool saved = model_available && fmpm_commit_internal(message->slot, &draft);
        fmpm_ui.internal_save = true;
        fmpm_ui.custom_result = saved ? FMPM_SAVE_OK : FMPM_SAVE_FAILED;
        fmpm_ui.redraw = true;
    }
    fmpm_internal_tail = tail + 1u;
}

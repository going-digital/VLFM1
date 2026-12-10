/* USB delivers frames in the IRQ. Only the main loop reads/writes flash or
 * sends replies. Yamaha's normal bulk-dump spacing gives flash time to commit. */
enum { FMPM_INTERNAL_QUEUE_SIZE = 8 };
static struct fmpm_internal_message {
    uint8_t slot, device;
    bool request;
    uint32_t queued_at;
    uint8_t payload[FMPM_INTERNAL_NATIVE_BYTES];
} fmpm_internal_queue[FMPM_INTERNAL_QUEUE_SIZE];
static volatile uint8_t fmpm_internal_head, fmpm_internal_tail;

static void fmpm_internal_enqueue(const struct fmpm_custom_block *block)
{
    if (!block->request && !fmpm_internal_native_valid(block->payload))
        return;
    uint8_t head = fmpm_internal_head;
    if ((uint8_t)(head - fmpm_internal_tail) == FMPM_INTERNAL_QUEUE_SIZE)
        return;
    struct fmpm_internal_message *message = &fmpm_internal_queue[head % FMPM_INTERNAL_QUEUE_SIZE];
    message->slot = block->slot;
    message->device = block->device;
    message->request = block->request;
    message->queued_at = plat_ms();
    if (!block->request)
        memcpy(message->payload, block->payload, sizeof(message->payload));
    fmpm_internal_head = head + 1u;
}

static bool fmpm_internal_send(const struct fmpm_internal_message *message)
{
    struct fmpm_internal_voice factory;
    const struct fmpm_internal_voice *voice =
        fmpm_performance_internal(&fmpm_voice.performance, message->slot, &factory);
    if (!voice || voice->bank > FMPM_CUSTOM_BANK)
        return true;
    uint8_t frame[FMPM_INTERNAL_NATIVE_FRAME_BYTES] = {
        0xf0, 0x43, message->device, 0x57, FMPM_INTERNAL_NATIVE_BYTES >> 7,
        FMPM_INTERNAL_NATIVE_BYTES & 127, FMPM_INTERNAL_NATIVE_ADDRESS, 0, message->slot,
    };
    fmpm_internal_native_encode(voice, frame + 9);
    unsigned sum = 0;
    for (unsigned i = 4; i < sizeof(frame) - 2; ++i)
        sum += frame[i];
    frame[sizeof(frame) - 2] = (uint8_t)(-sum & 127u);
    frame[sizeof(frame) - 1] = 0xf7;
#ifdef PLAT_HOST
    return plat_sysex_send(frame, sizeof(frame)) == 0;
#else
    return ann_wire_send(frame, sizeof(frame)) == 0;
#endif
}

static void fmpm_internal_midi(void)
{
    uint8_t tail = fmpm_internal_tail;
    uint32_t lock = plat_lock();
    bool pending = tail != fmpm_internal_head;
    plat_unlock(lock);
    if (!pending)
        return;
    const struct fmpm_internal_message *message = &fmpm_internal_queue[tail % FMPM_INTERNAL_QUEUE_SIZE];
    if (message->request) {
        if (plat_ms() - message->queued_at < 200u && !fmpm_internal_send(message))
            return;
    } else if (fmpm_editor.dest_bank != FMPM_INTERNAL_BANK || fmpm_editor.slot != message->slot ||
               fmpm_editor.phase < VOICE_EDITOR_FIELDS) {
        struct fmpm_internal_voice draft;
        fmpm_internal_native_record(&draft, message->payload);
        bool model_available = draft.bank != FMPM_CUSTOM_BANK || fmpm_custom_slots[draft.program];
        bool saved = model_available && fmpm_commit_internal(message->slot, &draft);
        fmpm_ui.internal_save = true;
        fmpm_ui.custom_result = saved ? FMPM_SAVE_OK : FMPM_SAVE_FAILED;
        fmpm_ui.redraw = true;
    }
    fmpm_internal_tail = tail + 1u;
}

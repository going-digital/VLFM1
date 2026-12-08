/* The previous render is already queued for SBC. A muted DMA half needs
 * one clear on output transition. Repeating the copy would use refill time. */
#if FM1B_BT_AUDIO && FM1B_AUDIO_AHEAD
static uint32_t audio_commit_bluetooth(uint32_t half, int mute)
{
    static unsigned muted;
    unsigned bit = 1u << half;
    if (!mute) {
        muted &= ~bit;
        return audio_commit(half);
    }
    if (muted & bit)
        return fm1_audio_free_half() == half && !(fm1_audio_pending() & FM1_AUDIO_HALF);

    volatile int32_t *dst = &abuf[half * HALF_WORDS];
    uint32_t flags = irq_save();
    uint32_t ok = fm1_audio_free_half() == half && !(fm1_audio_pending() & FM1_AUDIO_HALF);
    if (ok) {
        for (unsigned i = 0; i < HALF_WORDS; ++i)
            dst[i] = 0;
        ok = fm1_audio_free_half() == half && !(fm1_audio_pending() & FM1_AUDIO_HALF);
        if (ok)
            muted |= bit;
    }
    irq_restore(flags);
    return ok;
}
#endif

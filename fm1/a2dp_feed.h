#if BA_KEEP
/* In a steady stream the worker has finished both frames from the last
 * render. Pack the new PCM directly into those slots. Startup, disconnect
 * and a partially filled frame use the regular Bluetooth feed. */
static int own_bta_keep_block(const int32_t *pcm, uint32_t frames)
{
    if (!pcm || frames != BA_KEEP * BT_SBC_SAMPLES_PER_FRAME || !ba_keep_on || !ba_live ||
        ba_pcm_cnt || ba_keep_n != BA_KEEP || ba_keep_done.v != BA_KEEP ||
        ba.stage != BA_AV_READY || ba.paused || !ba.ch[BA_CH_MEDIA].dcid ||
        bti.mode != BTI_M_CONN || bti_st.phase != BTI_INQ_RUN || bp.stopping)
        return 0;
    for (unsigned k = 0; k < frames; k += 32u) {
        ba_qavg += ((int32_t)((bp_mq.w - bp_mq.r) << 8) - (int32_t)ba_qavg) >> 9;
        if (!k)
            ba_keep_flush();
        int16_t *out = ba_keep_pcm[k / BT_SBC_SAMPLES_PER_FRAME] + 2u * (k % BT_SBC_SAMPLES_PER_FRAME);
        for (unsigned i = 0; i < 2u * 32u; ++i) {
            int32_t value = (*pcm++ + 128) >> 8;
            out[i] = (int16_t)(value < -32768 ? -32768 : value > 32767 ? 32767 : value);
        }
        if ((k + 32u) % BT_SBC_SAMPLES_PER_FRAME == 0) {
            BA_SYNC();
            ba_keep_n++;
        }
    }
    return 1;
}
#endif


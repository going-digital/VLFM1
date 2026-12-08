#ifndef FMPM_TOUCH_WAH_H
#define FMPM_TOUCH_WAH_H

struct fmpm_touch_wah_config {
    unsigned distortion;
};

struct fmpm_touch_wah {
    union {
        struct {
            float input, pre_filter, pre_emphasis;
            float detector, peak, envelope;
            float band, low, wah;
        } plain;
        struct {
            float input, pre_filter, pre_emphasis;
            float detector, peak, held_peak, envelope;
            float band, low, wah;
            float drive_input, dc_block, drive_filter;
            float post_input[2], post_low[2], post_peak[2], post_shelf[2];
        } driven;
    };
};

void fmpm_touch_wah_process(struct fmpm_touch_wah *state, const struct fmpm_touch_wah_config *config,
                           unsigned frames, const float *mono, float *stereo);

#endif

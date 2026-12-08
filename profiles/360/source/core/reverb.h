#ifndef FMPM_REVERB_H
#define FMPM_REVERB_H

#include <stdint.h>

enum { FMPM_REVERB_RECORD_BYTES = 296 };

#ifdef FMPM_REVERB_WIDE_RING
enum { FMPM_REVERB_SAMPLES = 131072 };
#elif defined(FMPM_REVERB_PACKED)
enum { FMPM_REVERB_SAMPLES = 27093, FMPM_REVERB_SPAN = 64 };
#else
enum { FMPM_REVERB_SAMPLES = 32768 };
#endif

#ifdef FMPM_REVERB_REFERENCE
typedef double fmpm_reverb_real;
#else
typedef float fmpm_reverb_real;
#endif

struct fmpm_reverb {
#ifdef FMPM_SHARED_EFFECT_HISTORY
    float *delay;
#else
    float delay[FMPM_REVERB_SAMPLES];
#endif
    float history[15];
#ifdef FMPM_REVERB_PACKED
    struct { uint16_t head, start, end, age; } ports[48];
    uint8_t active_ports[48];
    uint8_t active_port_count;
    uint8_t span_cursor, span_end, diffusion_span;
    uint32_t elapsed;
    float *span_ports[48];
    float span_zero[FMPM_REVERB_SPAN], span_discard[FMPM_REVERB_SPAN];
#else
    uint32_t cursor;
#ifndef FMPM_REVERB_WIDE_RING
    uint16_t first_write_age[48];
    uint32_t elapsed;
#endif
#endif
    uint16_t offset[48];
    uint8_t allpass_mask, feedback_lines;
    fmpm_reverb_real input[6], allpass[6][4], feedback[6][4];
    fmpm_reverb_real early[2][4], late[2][2], early_mix, late_mix, return_gain[2];
};

/* A complete native capture record must have a verified delay schedule for
 * this ring size. Return gains are linear left/right coefficients. */
#ifdef FMPM_SHARED_EFFECT_HISTORY
/* The active history occupies the returned number of samples at the start of
 * ram. A negative return means the record does not fit or is invalid. */
int fmpm_reverb_reset_shared(struct fmpm_reverb *reverb, const uint8_t record[FMPM_REVERB_RECORD_BYTES],
                            const fmpm_reverb_real return_gain[2], float *ram, unsigned capacity);
#else
int fmpm_reverb_reset(struct fmpm_reverb *reverb, const uint8_t record[FMPM_REVERB_RECORD_BYTES],
                      const fmpm_reverb_real return_gain[2]);
#endif
/* Process mono send samples and write interleaved stereo wet output. */
void fmpm_reverb_process(struct fmpm_reverb *reverb, unsigned frames, const float *input, float *wet);

#endif

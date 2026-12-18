#define FMPM_USB_TEST_FULL_LEVEL 1
#define FMPM_NOISE_WORKER 1
/* Keep the audio job layout in sync with the separately compiled DSP. */
#define FMPM_Q31_NOISE 1
#define FMPM_TONE_OPTIMISATIONS 1
#define FMPM_CUSTOM_EFFECTS 1
#define FMPM_FACTORY_ROTARY 1
#define FMPM_FACTORY_COMPRESSOR_SYSTEM 1
#define FMPM_FACTORY_COMPRESSOR 1
#define FMPM_FACTORY_AURAL_EXCITER 1
#define FMPM_FACTORY_PITCH_CHANGE 1
#define FMPM_FACTORY_ROOM3 1
#define FMPM_FACTORY_TREMOLO 1
#define FMPM_FACTORY_TOUCH_WAH_SYSTEM 1
#define FMPM_FACTORY_TOUCH_WAH 1
#define FMPM_FACTORY_REFLECTION_RETURN 1
#define FMPM_FACTORY_EARLY_REF 1
#define FMPM_FACTORY_ECHO 1
#define FMPM_FACTORY_STEREO_DELAY 1
#define FMPM_FACTORY_VARIATION_SYMPHONIC 1
#define FMPM_FACTORY_SYMPHONIC 1
#define FMPM_FACTORY_MODULATION 1
#define FMPM_FACTORY_SOFTWARE_AMP 1
#define FMPM_FACTORY_SOFTWARE_DRIVE 1
#define FMPM_FACTORY_DELAY_LCR 1
#define FMPM_FACTORY_DELAY 1
#define FMPM_SHARED_EFFECT_HISTORY 1
#define FMPM_FACTORY_EQ 1
#define FMPM_REVERB_PACKED 1
#define FMPM_COMPACT_REVERB_RECORDS 1
#define FMPM_FACTORY_REVERB 1
#define FMPM_RENDER_PIPELINE 1
#ifndef FMPM_APP_H
#define FMPM_APP_H

#include "plat.h"

#define APP_NAME "VL FOR FM-1"
#define APP_BLOCK 256u
#define APP_BIG_FONT FONT_M
#if FMPM_RENDER_PIPELINE
#define FMPM_CANVAS_ROWS 32
#else
#define FMPM_CANVAS_ROWS 120
#endif
#define APP_CANVAS_PX (240u * FMPM_CANVAS_ROWS)
#define APP_BTDEV
#define APP_SYSEX
int app_sysex(const uint8_t *frame, uint32_t length);
#define APP_SYSEX_BYTE
void app_sysex_byte(uint8_t byte);
#define FMPM_CUSTOM_USB_RESET app_custom_usb_reset
void app_custom_usb_reset(void);
#ifndef PLAT_HOST
#define FMPM_CUSTOM_STORE_VIEW app_custom_store_view
const uint8_t *app_custom_store_view(uint32_t object, uint32_t length);
#endif
#define FMPM_VOICE_EDIT_PACKET app_voice_edit_packet
uint32_t app_voice_edit_packet(const uint8_t *frame, uint32_t size);
#ifndef FMPM_FACTORY_REVERB
#define FMPM_FACTORY_REVERB 0
#endif

enum { OBJ_PANEL, OBJ_BLE, OBJ_WIND_SETUP, OBJ_CUSTOM_FIRST, OBJ_INTERNAL_FIRST = OBJ_CUSTOM_FIRST + 6, OBJ_NOBJ = OBJ_INTERNAL_FIRST + 7 };
#define APP_STORE_MAP {0xDC000u, 0xDE000u, 0xDA000u, 0xC0000u, 0xC2000u, 0xC4000u, \
                      0xC6000u, 0xC8000u, 0xCA000u, 0xCC000u, 0xCE000u, 0xD0000u, 0xD2000u, \
                      0xD4000u, 0xD6000u, 0xD8000u}
/* Reuse the store's RAM for the Internal bank's group being committed. */
#define APP_STORE_BOUNCE 1

void app_init(void);
void app_render(int32_t *lr, uint32_t frames, uint32_t master_q12);
void app_panic(void);
void app_ui_init(void);
void app_frame(void);
void app_input_only(void);
void app_say(const char *first, const char *second);

#define APP_HOST_EXPECT
int app_expect(const char *what, int *value);

#endif

#define FMPM_DEMO_PLAYBACK 1

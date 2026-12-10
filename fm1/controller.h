#ifndef FMPM_CONTROLLER_H
#define FMPM_CONTROLLER_H

enum { FMPM_MIDI_ALL = 16, FMPM_MIDI_OFF = 17 };
enum { FMPM_THRU_OFF, FMPM_THRU_USB, FMPM_THRU_BLE };
enum { FMPM_SYSTEM_EDIT_STATUS = 0xf9, FMPM_SYSTEM_RESET = 0x7e };

struct fmpm_controller_setup {
    uint8_t mode, velocity_depth, velocity_offset, touch_time;
    uint8_t low_depth, low_offset, high_depth, high_offset;
    uint8_t breath_lock, lip_lock, receive_sysex, device;
    uint8_t thru, note_filter;
};

static const struct fmpm_controller_setup fmpm_controller_defaults = {
    .velocity_depth = 48, .velocity_offset = 80, .touch_time = 42,
    .low_depth = 27, .low_offset = 80, .high_depth = 37, .high_offset = 101,
    .receive_sysex = 1, .device = FMPM_MIDI_ALL, .note_filter = FMPM_MIDI_ALL,
};

struct fmpm_touch_eg {
    uint32_t clock, generation;
    int level;
    uint16_t rates[3], lead, countdown;
    uint8_t phase, starting_breath;
};

#endif

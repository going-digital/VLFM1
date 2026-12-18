struct fmpm_controller_field {
    const char *label;
    uint8_t offset, maximum;
    const char *const *choices;
};

#define CTL_FIELD(label, field, last, choices) {label, offsetof(struct fmpm_controller_setup, field), last, choices}
static const char *const fmpm_switch_labels[] = {"Off", "On"};
static const char *const fmpm_breath_modes[] = {"BC/WX", "Velocity", "Touch EG"};
static const char *const fmpm_module_modes[] = {"Voice", "VL-XG"};
static const char *const fmpm_thru_labels[] = {"Off", "USB", "Bluetooth"};
static const struct fmpm_controller_field fmpm_controller_fields[][4] = {
    [FMPM_BREATH_SETUP - FMPM_BREATH_SETUP] = {
        CTL_FIELD("Mode", mode, FMPM_BREATH_TOUCH, fmpm_breath_modes),
        CTL_FIELD("Velocity depth", velocity_depth, 127, NULL),
        CTL_FIELD("Velocity offset", velocity_offset, 127, NULL),
        CTL_FIELD("Touch EG time", touch_time, 127, NULL),
    },
    [FMPM_TOUCH_SETUP - FMPM_BREATH_SETUP] = {
        CTL_FIELD("AT low depth", low_depth, 127, NULL),
        CTL_FIELD("AT low offset", low_offset, 127, NULL),
        CTL_FIELD("AT high depth", high_depth, 127, NULL),
        CTL_FIELD("AT high offset", high_offset, 127, NULL),
    },
    [FMPM_MIDI_SETUP - FMPM_BREATH_SETUP] = {
        CTL_FIELD("Breath lock", breath_lock, 1, fmpm_switch_labels),
        CTL_FIELD("WX lip lock", lip_lock, 1, fmpm_switch_labels),
        CTL_FIELD("Receive SysEx", receive_sysex, 1, fmpm_switch_labels),
        CTL_FIELD("Device number", device, FMPM_MIDI_ALL, NULL),
    },
    [FMPM_MIDI_THRU - FMPM_BREATH_SETUP] = {
        CTL_FIELD("Output", thru, FMPM_THRU_BLE, fmpm_thru_labels),
        CTL_FIELD("Note filter", note_filter, FMPM_MIDI_ALL, NULL),
    },
    [FMPM_MODULE - FMPM_BREATH_SETUP] = {
        CTL_FIELD("Mode", xg_mode, 1, fmpm_module_modes),
        CTL_FIELD("XG part", xg_part, FMPM_MIDI_ALL, NULL),
    },
};
#undef CTL_FIELD

static uint8_t *fmpm_controller_value(const struct fmpm_controller_field *field)
{
    return (uint8_t *)&fmpm_ui.controller + field->offset;
}

static void fmpm_controller_input(int select, int value, uint32_t pressed)
{
    unsigned count = fmpm_ui.page >= FMPM_MIDI_THRU ? 2 : 4;
    fmpm_ui.wind_field = (uint8_t)fmpm_menu_step(fmpm_ui.wind_field, select, count);
    if (value) {
        const struct fmpm_controller_field *field =
            &fmpm_controller_fields[fmpm_ui.page - FMPM_BREATH_SETUP][fmpm_ui.wind_field];
        uint8_t *stored = fmpm_controller_value(field);
        *stored = (uint8_t)clamp(*stored + clamp(value, -127, 127), 0, field->maximum);
        if (fmpm_ui.page == FMPM_MODULE && fmpm_ui.wind_field == 1)
            fmpm_ui.controller.xg_channel = *stored;
        fmpm_ui.save_result = FMPM_SAVE_READY;
    }
    if (pressed & (1u << B_SAVE))
        fmpm_ui.save_pending = true;
}

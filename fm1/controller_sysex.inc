uint32_t app_voice_edit_packet(const uint8_t *frame, uint32_t size)
{
    if (size < 9 || frame[0] != 0xf0 || frame[1] != 0x43 || (frame[2] & 0xf0) != 0x10 ||
        !fmpm_sysex_allowed(frame[2] & 15))
        return 0;
    if (size == 9 && frame[4] == 0 && frame[5] == 0 && frame[8] == 0xf7) {
        uint8_t address = frame[6], value = frame[7];
        if ((frame[3] == 0x57 &&
             ((address >= 0x0a && address <= 0x17 && value < 128) ||
              (address == FMPM_SYSTEM_RESET && value <= 1))) ||
            (frame[3] == 0x4c && address == FMPM_SYSTEM_RESET && value == 0))
            return (uint32_t)value << 24 | (uint32_t)address << 16 |
                   FMPM_SYSTEM_EDIT_STATUS << 8 | (frame[2] & 15);
    }
    return fmpm_decode_voice_edit(frame, size);
}

static void fmpm_system_edit(uint8_t address, uint8_t value)
{
    volatile struct fmpm_controller_setup *setup = &fmpm_requests.controller;
    /* Voice / XG mode messages reset only the unlocked controller settings. */
    if (address >= 0x10 && address <= 0x17) {
        _Static_assert(offsetof(struct fmpm_controller_setup, high_offset) == 7,
                       "Consecutive Yamaha breath parameters");
        if (address == 0x10 && value > FMPM_BREATH_TOUCH)
            return;
        ((volatile uint8_t *)setup)[address - 0x10] = value;
    } else switch (address) {
    case FMPM_SYSTEM_RESET:
        fmpm_audio.xg_mode = value == 0;
        if (!setup->breath_lock) {
            setup->mode = FMPM_BREATH_WIND;
            fmpm_requests.breath_input = FMPM_BREATH_CC2;
            fmpm_requests.breath_curve = 0;
        }
        if (!setup->lip_lock)
            fmpm_requests.wx_expand = false;
        break;
    case 0x0a:
        if (value > FMPM_MIDI_ALL)
            return;
        fmpm_requests.channel = value;
        break;
    case 0x0b:
        if (value > 1)
            return;
        fmpm_requests.breath_input = value ? FMPM_BREATH_CC11 : FMPM_BREATH_CC2;
        break;
    case 0x0c:
        if (value < 48 || value > 80)
            return;
        fmpm_requests.breath_curve = (int)value - 64;
        break;
    case 0x0d:
        if (value > 1)
            return;
        setup->lip_lock = value;
        break;
    case 0x0e:
        if (value > 1)
            return;
        setup->breath_lock = value;
        break;
    case 0x0f:
        if (value > 1)
            return;
        fmpm_requests.wx_expand = value != 0;
        break;
    default:
        return;
    }
    fmpm_ui.channel = fmpm_requests.channel;
    fmpm_ui.breath_input = fmpm_requests.breath_input;
    fmpm_ui.breath_curve = fmpm_requests.breath_curve;
    fmpm_ui.wx_expand = fmpm_requests.wx_expand;
    fmpm_ui.controller = *setup;
    fmpm_ui.save_result = FMPM_SAVE_READY;
    fmpm_ui.redraw = true;
    fmpm_apply_panel_requests();
}

static void fmpm_forward_midi(uint32_t packet, uint8_t type, uint8_t channel)
{
    if ((type == 0x80 || type == 0x90) && channel == fmpm_audio.controller.note_filter)
        return;
    uint32_t destination = fmpm_audio.controller.thru == FMPM_THRU_USB ? TO_USB : TO_BLE_HOST;
    destination &= ~plat_midi_in_from();
    if (destination)
        plat_midi_send(packet, destination);
}

static void fmpm_follow_xg_program(uint8_t channel, uint8_t program)
{
    const struct fmpm_performance *perf = &fmpm_voice.performance;
    unsigned bank = perf->sources[0];
    if (!fmpm_audio.xg_mode || (bank != 81 && bank != 97) ||
        perf->preset.part[1] != bank || perf->preset.part[2] != perf->sources[32] ||
        perf->preset.part[3] != program)
        return;
    fmpm_audio.controller.note_filter = fmpm_requests.controller.note_filter = fmpm_ui.controller.note_filter = channel;
    fmpm_ui.redraw = true;
}

/* Shared colours and layout for the FM-1's 240-pixel LCD. */
#define FMPM_LCD_GREEN RGB(140, 184, 0)
#define FMPM_LCD_INK RGB(16, 22, 8)
#define FMPM_LCD_RULE RGB(92, 125, 0)
#define FMPM_LCD_UNLIT RGB(114, 153, 0)

#include "home_lcd.inc"

static void fmpm_lcd_right(int y, const felucca_font_t *font, const char *text)
{
    cv_text(227 - text_w(font, text), y, font, text, FMPM_LCD_INK);
}

static void fmpm_lcd_setting(int y, const char *label, const char *value)
{
    cv_text(13, y, &FONT_S, label, FMPM_LCD_INK);
    fmpm_lcd_right(y, &FONT_B, value);
}

static void fmpm_draw_wind_settings(int top)
{
    static const char *const breath_inputs[] = {
        [FMPM_BREATH_CC2] = "CC 2", [FMPM_BREATH_CC11] = "CC 11", [FMPM_BREATH_YAMAHA] = "Yamaha",
    };
    char value[5];
    cv_rect(8, 48 + 17 * fmpm_ui.wind_field - top, 224, 17, FMPM_LCD_UNLIT);
    fmpm_number(value, fmpm_ui.channel + 1);
    fmpm_lcd_setting(48 - top, "MIDI channel", fmpm_ui.channel == FMPM_MIDI_ALL ? "All" :
                     fmpm_ui.channel == FMPM_MIDI_OFF ? "Off" : value);
    fmpm_lcd_setting(65 - top, "Breath input", breath_inputs[fmpm_ui.breath_input]);
    int curve = fmpm_ui.breath_curve;
    value[0] = curve < 0 ? '-' : '+';
    fmpm_number(value + 1, (unsigned)(curve < 0 ? -curve : curve));
    fmpm_lcd_setting(82 - top, "Breath curve", value);
    fmpm_lcd_setting(99 - top, "WX lip", fmpm_ui.wx_expand ? "Expand" : "Normal");
}

static void fmpm_draw_controller_settings(int top)
{
    const struct fmpm_controller_field *fields = fmpm_controller_fields[fmpm_ui.page - FMPM_BREATH_SETUP];
    unsigned count = fmpm_ui.page == FMPM_MIDI_THRU ? 2 : 4;
    cv_rect(8, 48 + 17 * fmpm_ui.wind_field - top, 224, 17, FMPM_LCD_UNLIT);
    for (unsigned row = 0; row < count; ++row) {
        const struct fmpm_controller_field *field = &fields[row];
        unsigned setting = *fmpm_controller_value(field);
        char number[5];
        const char *value = number;
        if (field->choices)
            value = field->choices[setting];
        else if (field->maximum == FMPM_MIDI_ALL && setting == FMPM_MIDI_ALL)
            value = fmpm_ui.page == FMPM_MIDI_THRU ? "Thru" : "All";
        else
            fmpm_number(number, setting + (field->maximum == FMPM_MIDI_ALL));
        fmpm_lcd_setting(48 + 17 * row - top, field->label, value);
    }
}

static void fmpm_lcd_device_name(const char *name, int top)
{
    const felucca_font_t *font = &FONT_M;
    if (text_w(font, name) > 214)
        font = text_w(&FONT_S, name) <= 214 ? &FONT_S : &FONT_XS;
    cv_text(13, 52 - top, font, name, FMPM_LCD_INK);
}

static const char *fmpm_editor_effect_type_name(unsigned value, unsigned variant)
{
    switch (value) {
    case 0: return "No effect";
    case 1: return "Hall";
    case 2: return "Room";
    case 3: return "Stage";
    case 4: return "Plate";
    case 5: return "Delay L/C/R";
    case 6: return "Delay L/R";
    case 7: return "Echo";
    case 8: return "Cross Delay";
    case 9: return variant == 1 ? "Early Ref 2" : "Early Ref 1";
    case 10: return "Gate Reverb";
    case 11: return "Reverse Gate";
    case 64: return "Thru";
    case 65: return "Chorus";
    case 66: return "Celeste";
    case 67: return "Flanger";
    case 68: return "Symphonic";
    case 69: return "Rotary Speaker";
    case 70: return "Tremolo";
    case 72: return "Phaser";
    case 73: return "Distortion";
    case 74: return "Overdrive";
    case 75: return "Amp Simulator";
    case 76: return "3-band EQ";
    case 77: return "Stereo EQ";
    case 80: return "Pitch Change";
    case 81: return "Aural Exciter";
    case 82: return variant == 1 ? "Touch Wah+Dist" : "Touch Wah";
    case 83: return "Compressor";
    default: return NULL;
    }
}

static unsigned fmpm_editor_lcd_number(char out[8], int value)
{
    char reverse[5];
    unsigned count = 0, digits = 0;
    if (value < 0) {
        out[count++] = '-';
        value = -value;
    }
    do {
        reverse[digits++] = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    while (digits)
        out[count++] = reverse[--digits];
    out[count] = '\0';
    return count;
}

static void fmpm_editor_lcd_value(char out[32], const char *label, int value, int variant)
{
    if (label) {
        while (*label)
            *out++ = *label++;
        *out++ = ' ';
        *out++ = '(';
    }
    out += fmpm_editor_lcd_number(out, value);
    if (variant >= 0) {
        *out++ = '/';
        out += fmpm_number(out, (unsigned)variant);
    }
    if (label)
        *out++ = ')';
    *out = '\0';
}

static void fmpm_editor_lcd_effect(char out[32], unsigned address, unsigned value)
{
    if (address == 67) {
        fmpm_editor_lcd_value(out, value == 1 ? "System" : value == 0 ? "Insertion" : NULL, (int)value, -1);
    } else if (address == 68 || address == 92) {
        if (value == 0 || value == 127)
            fmpm_editor_lcd_value(out, value == 0 ? "Voice" : "Off", (int)value, -1);
        else
            fmpm_number(out, value + 1);
    } else {
        unsigned variant = *fmpm_editor_effect(address + 1);
        fmpm_editor_lcd_value(out, fmpm_editor_effect_type_name(value, variant), (int)value, (int)variant);
    }
}

static const char *fmpm_editor_cc_name(unsigned value, bool source)
{
    switch (value) {
    case 0: return source ? "Off" : "Bank select MSB";
    case 1: return "Mod wheel";
    case 2: return "Breath";
    case 4: return "Foot control";
    case 5: return "Portamento time";
    case 7: return "Volume";
    case 10: return "Pan";
    case 11: return "Expression";
    case 32: return "Bank select LSB";
    case 64: return "Sustain";
    case 65: return "Portamento";
    case 66: return "Sostenuto";
    case 67: return "Soft pedal";
    case 71: return "Resonance";
    case 74: return "Brightness";
    case 91: return "Reverb send";
    case 93: return "Chorus send";
    case 94: return "Variation send";
    case 96: return source ? "Aftertouch" : NULL;
    case 97: return source ? "Velocity" : NULL;
    case 98: return source ? "Pitch bend" : NULL;
    default: return value < 96 ? "CC" : NULL;
    }
}

static const char *fmpm_editor_note_name(char note[5], unsigned key)
{
    static const char pitch[][3] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    if (key > 127)
        return NULL;
    const char *name = pitch[key % 12];
    unsigned length = 0;
    note[length++] = name[0];
    if (name[1])
        note[length++] = name[1];
    if (key < 12)
        note[length++] = '-';
    note[length++] = (char)('0' + (key < 12 ? 1 : key / 12 - 1));
    note[length] = '\0';
    return note;
}

static const char *fmpm_editor_choice(const struct fmpm_editor_parameter *field, int value, char note[5])
{
    unsigned address = field->address;
    if (field->format == EDIT_MODEL_OPTION)
        return value ? "On" : "Off";
    switch (field->group) {
    case EDIT_VOICE:
        if (address == 0x0e && field->format == EDIT_CENTERED_PART)
            return value == -64 ? "Random" : value == 0 ? "Center" : NULL;
        if (field->format == EDIT_PART && (address == 0x0f || address == 0x10))
            return fmpm_editor_note_name(note, value);
        if ((unsigned)value > 2)
            return NULL;
        if (field->format == EDIT_PART && field->maximum == 1 && value < 2) {
            if (address == 0x05)
                return value ? "Poly" : "Mono";
            return value ? "On" : "Off";
        }
        if (field->format == EDIT_HEADER && address == 0x0a)
            return value == 0 ? "Low note" : value == 1 ? "High note" : "Last note";
        if (field->format == EDIT_HEADER && address == 0x0d && value < 2)
            return value ? "Fingered" : "Full time";
        if (field->format == EDIT_ELEMENT && address == 0x0a && value < 2)
            return value ? "Volume" : "Breath";
        break;
    case EDIT_CONTROL:
        if (field->maximum == 98 || (field->format == EDIT_PART && address == 0x52))
            return fmpm_editor_cc_name(value, field->format != EDIT_PART);
        if (field->format == EDIT_ELEMENT && address == 0x1c && (unsigned)value < 2)
            return value ? "Minimum" : "Center";
        break;
    case EDIT_FILTER_EG:
        if (field->format == EDIT_MISC && (address == 0x17 || address == 0x19))
            return fmpm_editor_note_name(note, value);
        break;
    case EDIT_MODEL:
        if (address == 0x2a0 && (unsigned)value < 4) {
            static const char *const drivers[] = {"Pipe + breath noise", "String + breath noise", "Pipe", "String"};
            return drivers[value];
        }
        if (address == 0x42 || address == 0x43)
            return fmpm_editor_note_name(note, value);
        if (address == 0xcb && (unsigned)value < 3)
            return value == 0 ? "Fixed pickup" : value == 1 ? "Distance" : "Length ratio";
        if (address == 0x35c && (unsigned)value < 3)
            return value == 0 ? "Off" : value == 1 ? "Normal" : "Hold";
        if ((unsigned)value > 1)
            return NULL;
        if (address == 0x60)
            return value ? "On" : "Off";
        if (address == 0x63 || address == 0x18a || address == 0x2e1)
            return value ? "Key tracked" : "Absolute";
        if (address == 0xee)
            return value ? "Length ratio" : "Absolute";
        if (address == 0x1f4)
            return value ? "Wide" : "Normal";
        break;
    default:
        break;
    }
    return NULL;
}

static void fmpm_draw_curve_editor(int top)
{
    struct fmpm_curve_edit view = {0};
    fmpm_editor_curve(0, 0, &view);
    fmpm_lcd_device_name(fmpm_curve_names[fmpm_editor.curve], top);
    char value[8], lane[] = "Lane 1";
    lane[5] += fmpm_editor.curve_lane;
    fmpm_editor_lcd_number(value, view.value);
    cv_text(13, 87 - top, &FONT_M, value, FMPM_LCD_INK);
    if (view.lanes > 1)
        fmpm_lcd_right(94 - top, &FONT_S, lane);
}

#if FMPM_FACTORY_REVERB || FMPM_FACTORY_EQ
static void fmpm_draw_fx_profile(int top)
{
    static const uint8_t offsets[] = {0, 20, 41, 80};
    for (unsigned i = 0; i < sizeof(offsets); ++i) {
        char value[32];
        unsigned offset = offsets[i];
        fmpm_editor_lcd_effect(value, offset, *fmpm_editor_effect(offset));
        fmpm_lcd_setting(47 + 17 * (int)i - top, fmpm_editor_groups[EDIT_REVERB + i], value);
    }
}
#endif

static void fmpm_draw_voice_editor(int top, unsigned rows)
{
    bool internal = fmpm_editor.dest_bank == FMPM_INTERNAL_BANK;
    char slot[5];
    slot[0] = internal ? 'I' : 'C';
    fmpm_number(slot + 1, fmpm_editor.slot + 1);
    fmpm_lcd_right(13 - top, &FONT_M, slot);
    if (fmpm_editor.phase == VOICE_EDITOR_DESTINATION) {
        fmpm_draw_lcd_name(fmpm_editor.name, top, rows);
        const char *status = fmpm_editor.import_busy ? "Slot busy with USB import" :
            fmpm_editor.save_result == FMPM_SAVE_FAILED ? "Voice unavailable" :
            fmpm_editor.replace_confirmed ? "Confirm replacement" :
            internal ? "Internal slot" : fmpm_custom_slots[fmpm_editor.slot] ? "Occupied slot" : "Empty slot";
        cv_text(13, 98 - top, &FONT_B, status, FMPM_LCD_INK);
    } else if (fmpm_editor.phase == VOICE_EDITOR_MENU) {
        fmpm_lcd_device_name(fmpm_editor_groups[fmpm_editor.group], top);
    } else if (fmpm_editor.phase == VOICE_EDITOR_EXIT) {
        fmpm_lcd_device_name(fmpm_editor.discard_selected ? "Discard changes" : "Keep editing", top);
        cv_text(13, 94 - top, &FONT_B, "Unsaved voice changes", FMPM_LCD_INK);
    } else if (fmpm_editor.phase == VOICE_EDITOR_FIELDS) {
        if (fmpm_editor.group == EDIT_CURVES) {
            fmpm_draw_curve_editor(top);
            return;
        }
#if FMPM_FACTORY_REVERB || FMPM_FACTORY_EQ
        if (fmpm_editor.group == EDIT_FX_PROFILE) {
            fmpm_draw_fx_profile(top);
            return;
        }
#endif
        const struct fmpm_editor_parameter *parameter = &fmpm_editor_parameters[fmpm_editor.field];
        fmpm_lcd_device_name(parameter->name, top);
        const uint8_t *raw = fmpm_editor_value(parameter);
        if (raw) {
            char value[32];
            if (parameter->format == EDIT_EFFECT_INFO || parameter->format == EDIT_EFFECT_ROUTE) {
                fmpm_editor_lcd_effect(value, parameter->address, *raw);
            } else if (parameter->format == EDIT_NAME) {
                unsigned length = parameter->address;
                memcpy(value, fmpm_editor_name(length), length);
                value[length] = '\0';
                unsigned position = fmpm_editor.name_position % length;
                char character = value[position];
                value[position] = '\0';
                int x = 13 + text_w(&FONT_M, value);
                value[position] = character;
                cv_rect(x, 100 - top, 11, 1, FMPM_LCD_INK);
            } else {
                char note[5];
                int number = fmpm_editor_number(parameter, raw);
                fmpm_editor_lcd_value(value, fmpm_editor_choice(parameter, number, note), number, -1);
            }
            const felucca_font_t *font = text_w(&FONT_M, value) <= 214 ? &FONT_M : &FONT_S;
            cv_text(13, 77 - top, font, value, FMPM_LCD_INK);
        }
        if (fmpm_editor.preview_failed)
            fmpm_lcd_right(102 - top, &FONT_S, "Audition failed");
        else if (fmpm_editor.save_result == FMPM_SAVE_FAILED)
            fmpm_lcd_right(102 - top, &FONT_S, "Save failed");
        else if (fmpm_editor.changed)
            fmpm_lcd_right(102 - top, &FONT_S, "Edited");
        else if (fmpm_editor.save_result == FMPM_SAVE_OK)
            fmpm_lcd_right(102 - top, &FONT_S, "Saved");
    } else {
        cv_text(13, 55 - top, &FONT_M, fmpm_editor.phase == VOICE_EDITOR_SAVING ? "Saving voice" : "Loading voice",
                FMPM_LCD_INK);
    }
}

static void fmpm_draw_pairing(int top)
{
    char name[21] = "";
    if (btdev_busy())
        memcpy(name, btdev_name(), sizeof(name));
    else
        btdev_found(btdev_pick(), name, NULL);
    fmpm_lcd_device_name(name[0] ? name : "Looking for devices", top);
    cv_text(13, 87 - top, &FONT_B, btdev_word(fmpm_ui.pair_event), FMPM_LCD_INK);
}

#if FM1B_BT_AUDIO
static void fmpm_draw_bluetooth_audio(int top)
{
    static const char *const status[] = {
        "Off", "Scanning", "Select a device", "No devices found", "Connecting",
        "Connected", "Setting up audio", "Streaming", "Connection refused",
        "No saved device", "Connection failed", "Ready",
    };
    int state = fmpm_bt.state;
    const char *line = status[state];
    if (state == PLAT_BTA_STREAMING && !plat_bta_out_device())
        line = "FM-1 output";
    fmpm_lcd_device_name(fmpm_bt.name[0] ? fmpm_bt.name : line, top);
    if (fmpm_bt.name[0])
        cv_text(13, 87 - top, &FONT_B, line, FMPM_LCD_INK);
}
#endif

static const char *fmpm_usb_status(void)
{
    static const char *const labels[] = {"USB device", "USB host: waiting", "USB host: MIDI connected"};
    return labels[fmpm_ui.usb_state];
}

static void fmpm_draw_patch_strip(const struct fmpm_panel_view *view, int top, unsigned rows)
{
    static const char *const titles[] = {
        [FMPM_BREATH_SETUP] = "BREATH", [FMPM_TOUCH_SETUP] = "TOUCH EG",
        [FMPM_MIDI_SETUP] = "MIDI SETUP", [FMPM_MIDI_THRU] = "MIDI THRU",
        [FMPM_WIND] = "WIND", [FMPM_PAIR] = "BLUETOOTH MIDI", [FMPM_VOICE_EDITOR] = "VOICE EDIT",
        [FMPM_GLOBAL] = "GLOBAL", [FMPM_USB] = "USB", [FMPM_DIAGNOSTICS] = "DIAGNOSTICS",
#if FMPM_DEMO_PLAYBACK
        [FMPM_DEMOS] = "DEMO SONGS",
#endif
#if FM1B_BT_AUDIO
        [FMPM_AUDIO_OUTPUT] = "BLUETOOTH AUDIO",
#endif
    };
    cv_begin(240, rows, FMPM_LCD_GREEN);
    if (fmpm_ui.page == FMPM_HOME) {
        fmpm_draw_home_patch(view, top, rows);
    } else {
        const char *title = titles[fmpm_ui.page];
        if (fmpm_ui.page == FMPM_VOICE_EDITOR) {
            if (fmpm_editor.phase == VOICE_EDITOR_FIELDS)
                title = fmpm_editor_groups[fmpm_editor.group];
            else if (fmpm_editor.phase == VOICE_EDITOR_DESTINATION && fmpm_editor.copy)
                title = "COPY TO";
            else if (fmpm_editor.group >= EDIT_REVERB)
                title = "EFFECTS";
        }
        cv_text(13, 13 - top, &FONT_M, title, FMPM_LCD_INK);
        cv_rect(13, 42 - top, 214, 1, FMPM_LCD_RULE);
        cv_rect(13, 119 - top, 214, 1, FMPM_LCD_RULE);
        if (view->failed) {
            cv_text(13, 52 - top, &FONT_M, "SYNTH ERROR", FMPM_LCD_INK);
        } else {
            switch (fmpm_ui.page) {
            case FMPM_WIND:
                fmpm_draw_wind_settings(top);
                break;
            case FMPM_BREATH_SETUP:
            case FMPM_TOUCH_SETUP:
            case FMPM_MIDI_SETUP:
            case FMPM_MIDI_THRU:
                fmpm_draw_controller_settings(top);
                break;
            case FMPM_GLOBAL:
                fmpm_lcd_device_name(fmpm_global_pages[fmpm_ui.global_item].name, top);
                break;
            case FMPM_USB:
                fmpm_lcd_device_name(fmpm_usb_status(), top);
                break;
            case FMPM_DIAGNOSTICS:
                break;
                break;
            case FMPM_PAIR:
                fmpm_draw_pairing(top);
                break;
            case FMPM_VOICE_EDITOR:
                fmpm_draw_voice_editor(top, rows);
                break;
#if FMPM_DEMO_PLAYBACK
            case FMPM_DEMOS: {
                char number[] = "00/00";
                unsigned song = fmpm_ui.demo_index + 1u;
                number[0] += song / 10u;
                number[1] += song % 10u;
                number[3] += DEMO_COUNT / 10u;
                number[4] += DEMO_COUNT % 10u;
                fmpm_lcd_right(13 - top, &FONT_M, number);
                fmpm_draw_lcd_name(demo_songs[fmpm_ui.demo_index].name, top, rows);
                cv_text(13, 97 - top, &FONT_S, view->demo_playing ? "PLAY Stop" : "PLAY Start", FMPM_LCD_INK);
                fmpm_lcd_right(97 - top, &FONT_S, "SELECT Song");
                break;
            }
#endif
#if FM1B_BT_AUDIO
            case FMPM_AUDIO_OUTPUT:
                fmpm_draw_bluetooth_audio(top);
                break;
#endif
            case FMPM_HOME:
                break;
            }
        }
    }
    cv_blit(0, top);
}

static void fmpm_draw_patch(const struct fmpm_panel_view *view)
{
    for (int top = 0; top < 120; top += FMPM_CANVAS_ROWS) {
        unsigned rows = 120 - top < FMPM_CANVAS_ROWS ? 120 - top : FMPM_CANVAS_ROWS;
        fmpm_draw_patch_strip(view, top, rows);
    }
}

static void fmpm_draw_lcd_meter(unsigned breath, int top)
{
    char value[4];
    fmpm_number(value, breath);
    cv_text(13, 8 - top, &FONT_M, "BREATH", FMPM_LCD_INK);
    fmpm_lcd_right(8 - top, &FONT_M, value);
    const unsigned lit = (16u * breath + 63u) / 127u;
    for (unsigned i = 0; i < 16u; ++i) {
        int x = 13 + (214 * (int)i) / 16;
        int next = 13 + (214 * (int)(i + 1u)) / 16;
        cv_rect(x, 35 - top, next - x - (i < 15u ? 2 : 0), 13,
                i < lit ? FMPM_LCD_INK : FMPM_LCD_UNLIT);
    }
}

static void fmpm_update_lcd_meter(unsigned before, unsigned after)
{
    char old_value[4], value[4];
    fmpm_number(old_value, before);
    fmpm_number(value, after);
    unsigned old_width = text_w(&FONT_M, old_value);
    unsigned value_width = text_w(&FONT_M, value);
    unsigned width = (old_width > value_width ? old_width : value_width) + 2u * FONT_M.pad;
    cv_begin(width, FONT_M.h, FMPM_LCD_GREEN);
    cv_text(width - FONT_M.pad - value_width, 0, &FONT_M, value, FMPM_LCD_INK);
    cv_blit(227u + FONT_M.pad - width, 128u);

    unsigned old_lit = (16u * before + 63u) / 127u;
    unsigned lit = (16u * after + 63u) / 127u;
    if (old_lit == lit)
        return;
    unsigned first = old_lit < lit ? old_lit : lit;
    unsigned end = old_lit < lit ? lit : old_lit;
    unsigned left = 214u * first / 16u;
    unsigned span = 214u * end / 16u - left;
    cv_begin(span, 13, FMPM_LCD_GREEN);
    for (unsigned i = first; i < end; ++i) {
        unsigned x = 214u * i / 16u;
        unsigned next = 214u * (i + 1u) / 16u;
        cv_rect(x - left, 0, next - x - (i < 15u ? 2 : 0), 13,
                i < lit ? FMPM_LCD_INK : FMPM_LCD_UNLIT);
    }
    cv_blit(13u + left, 155u);
}

static void fmpm_draw_lcd_input(int y, const felucca_font_t *font, const char *port, const char *octave)
{
    int x = cv_text(13, y, font, "MIDI", FMPM_LCD_INK);
    cv_text(x + 8, y, font, port, FMPM_LCD_INK);
    x = 227 - text_w(font, octave);
    cv_text(x - 8 - text_w(font, "OCT"), y, font, "OCT", FMPM_LCD_INK);
    cv_text(x, y, font, octave, FMPM_LCD_INK);
}

static void fmpm_draw_diagnostics(int top)
{
    char value[5];
    unsigned length = fmpm_number(value, fmpm_ui.audio_cpu > 999 ? 999 : fmpm_ui.audio_cpu);
    value[length] = '%';
    value[length + 1] = '\0';
    fmpm_lcd_setting(54 - top, "CPU load", value);
    fmpm_number(value, fmpm_ui.audio_xruns > 999 ? 999 : fmpm_ui.audio_xruns);
    fmpm_lcd_setting(77 - top, "Underruns", fmpm_ui.audio_xruns > 999 ? "999+" : value);
}

static void fmpm_draw_status_strip(const struct fmpm_panel_view *view, bool activity, int top, unsigned rows)
{
    static const char *const ports[NPORTS] = {"USB", "BLE", "TRS"};
    static const char *const octaves[] = {"-2", "-1", "0", "+1", "+2"};
    const char *port = activity && view->port < NPORTS ? ports[view->port] : "--";
    const char *octave = octaves[fmpm_ui.octave + 2];

    cv_begin(240, rows, FMPM_LCD_GREEN);
    if (top < 48)
        fmpm_draw_lcd_meter(view->breath, top);
    if (top + (int)rows > 48) {
        switch (fmpm_ui.page) {
        case FMPM_WIND:
        case FMPM_BREATH_SETUP:
        case FMPM_TOUCH_SETUP:
        case FMPM_MIDI_SETUP:
        case FMPM_MIDI_THRU: {
            static const char *const save_status[] = {"SAVE Store setup", "Setup saved", "Save failed"};
            cv_rect(13, 49 - top, 214, 1, FMPM_LCD_RULE);
            cv_text(13, 56 - top, &FONT_S, "SELECT Field", FMPM_LCD_INK);
            fmpm_lcd_right(56 - top, &FONT_S, "K1 Value");
            cv_text(13, 78 - top, &FONT_S, "GLO Menu", FMPM_LCD_INK);
            fmpm_lcd_right(78 - top, &FONT_S, save_status[fmpm_ui.save_result]);
            fmpm_draw_lcd_input(101 - top, &FONT_S, port, octave);
            break;
        }
        case FMPM_GLOBAL:
            cv_text(13, 56 - top, &FONT_S, "SELECT Page", FMPM_LCD_INK);
            fmpm_lcd_right(56 - top, &FONT_S, "SEL Open");
            break;
        case FMPM_USB:
            cv_text(13, 56 - top, &FONT_S, "SEL Switch USB mode", FMPM_LCD_INK);
            fmpm_lcd_right(78 - top, &FONT_S, "GLO Menu");
            break;
        case FMPM_DIAGNOSTICS:
            fmpm_draw_diagnostics(top);
            fmpm_draw_lcd_input(101 - top, &FONT_S, port, octave);
            break;
        case FMPM_PAIR:
            cv_rect(13, 49 - top, 214, 1, FMPM_LCD_RULE);
            if (btdev_busy()) {
                cv_text(13, 56 - top, &FONT_S, "SEL Disconnect", FMPM_LCD_INK);
            } else {
                cv_text(13, 56 - top, &FONT_S, "SELECT Device", FMPM_LCD_INK);
                fmpm_lcd_right(56 - top, &FONT_S, "SEL Connect");
            }
            fmpm_draw_lcd_input(85 - top, &FONT_M, port, octave);
            break;
        case FMPM_VOICE_EDITOR:
            cv_rect(13, 49 - top, 214, 1, FMPM_LCD_RULE);
            if (fmpm_editor.phase == VOICE_EDITOR_DESTINATION) {
                if (fmpm_editor.copy) {
                    cv_text(13, 56 - top, &FONT_S, "SELECT Bank", FMPM_LCD_INK);
                    cv_text(13, 78 - top, &FONT_S, "PRESET Slot", FMPM_LCD_INK);
                    fmpm_lcd_right(56 - top, &FONT_S, "SEL / SAVE Copy");
                } else {
                    fmpm_lcd_right(56 - top, &FONT_S, "SEL Retry");
                }
                fmpm_lcd_right(78 - top, &FONT_S, "HOME Cancel");
            } else if (fmpm_editor.phase == VOICE_EDITOR_MENU || fmpm_editor.phase == VOICE_EDITOR_EXIT) {
                bool exit = fmpm_editor.phase == VOICE_EDITOR_EXIT;
                cv_text(13, 56 - top, &FONT_S, exit ? "SELECT Choice" : "SELECT Group", FMPM_LCD_INK);
                fmpm_lcd_right(56 - top, &FONT_S, exit ? "SEL Confirm" : "SEL Open");
                if (fmpm_editor.changed)
                    fmpm_lcd_right(78 - top, &FONT_S, exit ? "SAVE Store and exit" : "SAVE Store");
            } else if (fmpm_editor.phase == VOICE_EDITOR_FIELDS) {
                if (fmpm_editor.group == EDIT_CURVES) {
                    struct fmpm_curve_edit view = {0};
                    fmpm_editor_curve(0, 0, &view);
                    char point[] = "K2 Point 00", key[] = "K3 Key 000";
                    point[9] += fmpm_editor.curve_point / 10;
                    point[10] += fmpm_editor.curve_point % 10;
                    fmpm_number(key + 7, view.key);
                    cv_text(13, 56 - top, &FONT_S, "SELECT Curve", FMPM_LCD_INK);
                    fmpm_lcd_right(56 - top, &FONT_S, "K1 Value");
                    cv_text(13, 78 - top, &FONT_S, fmpm_editor.curve_point ? point : "K2 Base", FMPM_LCD_INK);
                    if (fmpm_editor.curve_point)
                        fmpm_lcd_right(78 - top, &FONT_S, key);
                    if (view.lanes > 1)
                        cv_text(13, 100 - top, &FONT_S, "K4 Lane", FMPM_LCD_INK);
                    fmpm_lcd_right(100 - top, &FONT_S, "SAVE Store");
                    break;
                }
#if FMPM_FACTORY_REVERB || FMPM_FACTORY_EQ
                if (fmpm_editor.group == EDIT_FX_PROFILE) {
                    char number[8];
                    fmpm_editor_lcd_number(number, fmpm_editor.effect_profile);
                    cv_text(13, 56 - top, &FONT_S, "K1 Choose effects", FMPM_LCD_INK);
                    fmpm_lcd_right(56 - top, &FONT_S, fmpm_editor.effect_profile ? number : "Voice settings");
                    fmpm_lcd_right(78 - top, &FONT_S, "SAVE Store");
                    cv_text(13, 78 - top, &FONT_S, "FX Menu", FMPM_LCD_INK);
                    break;
                }
#endif
                cv_text(13, 56 - top, &FONT_S, "SELECT Parameter", FMPM_LCD_INK);
                const struct fmpm_editor_parameter *parameter = &fmpm_editor_parameters[fmpm_editor.field];
                const bool read_only =
#if !(FMPM_FACTORY_REVERB || FMPM_FACTORY_EQ)
                    parameter->format == EDIT_EFFECT_INFO ||
#endif
                    (parameter->format == EDIT_EFFECT_ROUTE && !fmpm_editor_route_editable(parameter));
                fmpm_lcd_right(56 - top, &FONT_S, read_only ? "Saved setting" : "K1 Value");
                cv_text(13, 78 - top, &FONT_S, fmpm_editor.group >= EDIT_REVERB ? "FX Menu" : "EDIT Menu", FMPM_LCD_INK);
                fmpm_lcd_right(78 - top, &FONT_S, "SAVE Store");
                if (parameter->format == EDIT_NAME)
                    cv_text(13, 100 - top, &FONT_S, "K2 Character", FMPM_LCD_INK);
                else if (parameter->format == EDIT_KEY_PITCH || parameter->format == EDIT_KEY_SENSITIVITY) {
                    char key[] = "K2 Key 000";
                    fmpm_number(key + 7, fmpm_editor.key);
                    cv_text(13, 100 - top, &FONT_S, key, FMPM_LCD_INK);
                } else
                    cv_text(13, 100 - top, &FONT_S, "HOME Exit", FMPM_LCD_INK);
            }
            break;
#if FM1B_BT_AUDIO
        case FMPM_AUDIO_OUTPUT: {
            static const char *const actions[] = {"Choose device", "Scan", "Connect", "Reconnect last",
                                                 "Disconnect", "Switch output"};
            cv_rect(13, 49 - top, 214, 1, FMPM_LCD_RULE);
            cv_text(13, 53 - top, &FONT_M, actions[fmpm_bt.field], FMPM_LCD_INK);
            cv_text(13, 81 - top, &FONT_S, "SELECT Action", FMPM_LCD_INK);
            fmpm_lcd_right(81 - top, &FONT_S, fmpm_bt.field == AUDIO_DEVICE ? "K1 Device" : "SEL Run");
            fmpm_draw_lcd_input(103 - top, &FONT_S, port, octave);
            break;
        }
#endif
#if FMPM_DEMO_PLAYBACK
        case FMPM_DEMOS:
            cv_rect(13, 61 - top, 214, 1, FMPM_LCD_RULE);
            fmpm_draw_lcd_input(85 - top, &FONT_M, port, octave);
            break;
#endif
        case FMPM_HOME:
            fmpm_draw_home_status(top);
            fmpm_draw_lcd_input(85 - top, &FONT_M, port, octave);
            break;
        }
    }
    cv_blit(0, 120 + top);
}

static void fmpm_draw_status(const struct fmpm_panel_view *view, bool activity, int height)
{
    for (int top = 0; top < height; top += FMPM_CANVAS_ROWS) {
        unsigned rows = height - top < FMPM_CANVAS_ROWS ? height - top : FMPM_CANVAS_ROWS;
        fmpm_draw_status_strip(view, activity, top, rows);
    }
}

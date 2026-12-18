/* The audio owner prepares and auditions the draft. The panel owns it
 * between requests, and the main loop commits it to the selected bank. */
enum fmpm_editor_format {
    EDIT_PART, EDIT_CENTERED_PART, EDIT_DETUNE, EDIT_MISC, EDIT_CENTERED_MISC, EDIT_HEADER, EDIT_NAME,
    EDIT_EFFECT, EDIT_EFFECT_INFO, EDIT_EFFECT_ROUTE, EDIT_EQ, EDIT_VARIATION_EQ, EDIT_STEREO_EQ, EDIT_COMPRESSOR, EDIT_EXCITER, EDIT_TREMOLO, EDIT_MONO_DRIVE, EDIT_VARIATION_DRIVE, EDIT_AMP, EDIT_DRIVE_MIX,
    EDIT_DELAY_COMMON, EDIT_DELAY_LCR, EDIT_DELAY_LR, EDIT_ECHO, EDIT_CROSS, EDIT_STEREO_DELAY,
    EDIT_DELAY_TAP, EDIT_DELAY_LCR_TAP, EDIT_DELAY_LR_TAP, EDIT_ECHO_TAP,
    EDIT_ELEMENT, EDIT_SIGNED_ELEMENT, EDIT_SIGNED_PAIR, EDIT_CUTOFF, EDIT_KEY_PITCH, EDIT_KEY_SENSITIVITY,
    EDIT_DELAY_LENGTH, EDIT_MODEL_OPTION,
};
enum fmpm_editor_group {
    EDIT_CONTROL, EDIT_FILTER_EG, EDIT_VIBRATO, EDIT_VOICE, EDIT_TUNING, EDIT_CURVES, EDIT_MODEL,
    EDIT_REVERB, EDIT_CHORUS, EDIT_VARIATION, EDIT_DISTORTION,
#if FMPM_FACTORY_REVERB || FMPM_FACTORY_EQ
    EDIT_FX_PROFILE,
#endif
    EDIT_GROUPS,
};
static const char *const fmpm_editor_groups[EDIT_GROUPS] = {
    "Controllers", "Filter & EG", "Vibrato", "Voice & Mixer", "Tuning", "Model Curves", "Expert Model",
    "Reverb", "Chorus", "Variation", "Distortion",
#if FMPM_FACTORY_REVERB || FMPM_FACTORY_EQ
    "FX Setup",
#endif
};
static const struct fmpm_editor_parameter {
    const char *name;
    uint16_t address;
    int16_t minimum;
    uint16_t maximum;
    uint8_t format, group;
} fmpm_editor_parameters[] = {
    {"Voice transpose", 0x08, -24, 24, EDIT_CENTERED_PART, EDIT_VOICE},
    {"Velocity depth", 0x0c, 0, 127, EDIT_PART, EDIT_VOICE},
    {"Velocity offset", 0x0d, 0, 127, EDIT_PART, EDIT_VOICE},
    {"Bend up", 0x23, -24, 24, EDIT_CENTERED_PART, EDIT_VOICE},
    {"Bend down", 0x68, -24, 24, EDIT_CENTERED_PART, EDIT_VOICE},
    {"Portamento", 0x60, 0, 1, EDIT_PART, EDIT_VOICE},
    {"Portamento time", 0x61, 0, 127, EDIT_PART, EDIT_VOICE},
    {"Volume", 0x0b, 0, 127, EDIT_PART, EDIT_VOICE},
    {"Pan", 0x0e, -64, 63, EDIT_CENTERED_PART, EDIT_VOICE},
    {"Dry level", 0x11, 0, 127, EDIT_PART, EDIT_VOICE},
    {"Voice name", 8, 32, 126, EDIT_NAME, EDIT_VOICE},
    {"Element name", 10, 32, 126, EDIT_NAME, EDIT_VOICE},
    {"MIDI low note", 0x0f, 0, 127, EDIT_PART, EDIT_VOICE},
    {"MIDI high note", 0x10, 0, 127, EDIT_PART, EDIT_VOICE},
    {"Mono / Poly assignment", 0x05, 0, 1, EDIT_PART, EDIT_VOICE},
    {"Note priority", 0x0a, 0, 2, EDIT_HEADER, EDIT_VOICE},
    {"Portamento mode", 0x0d, 0, 1, EDIT_HEADER, EDIT_VOICE},
    {"Voice level", 0x09, 0, 127, EDIT_HEADER, EDIT_VOICE},
    {"Expression mode", 0x0a, 0, 1, EDIT_ELEMENT, EDIT_VOICE},
    {"Receive notes", 0x2e, 0, 1, EDIT_PART, EDIT_VOICE},
    {"Receive control changes", 0x2c, 0, 1, EDIT_PART, EDIT_VOICE},
    {"Receive program change", 0x2b, 0, 1, EDIT_PART, EDIT_VOICE},
    {"Receive bank select", 0x39, 0, 1, EDIT_PART, EDIT_VOICE},
    {"Receive bend", 0x29, 0, 1, EDIT_PART, EDIT_VOICE},
    {"Receive aftertouch", 0x2a, 0, 1, EDIT_PART, EDIT_VOICE},
    {"Receive modulation", 0x31, 0, 1, EDIT_PART, EDIT_VOICE},
    {"Receive expression", 0x34, 0, 1, EDIT_PART, EDIT_VOICE},
    {"Receive hold", 0x35, 0, 1, EDIT_PART, EDIT_VOICE},
    {"Receive portamento", 0x36, 0, 1, EDIT_PART, EDIT_VOICE},
    {"Receive soft pedal", 0x38, 0, 1, EDIT_PART, EDIT_VOICE},
    {"Receive RPN", 0x2f, 0, 1, EDIT_PART, EDIT_VOICE},
    {"Receive NRPN", 0x30, 0, 1, EDIT_PART, EDIT_VOICE},
    {"Receive volume", 0x32, 0, 1, EDIT_PART, EDIT_VOICE},
    {"Receive pan", 0x33, 0, 1, EDIT_PART, EDIT_VOICE},
    {"Receive CC66", 0x37, 0, 1, EDIT_PART, EDIT_VOICE},
#define CONTROL(name, address) \
    {name " source", address, 0, 98, EDIT_ELEMENT, EDIT_CONTROL}, \
    {name " depth", address + 1, -127, 127, EDIT_SIGNED_PAIR, EDIT_CONTROL}, \
    {name " curve", address + 3, -16, 16, EDIT_SIGNED_ELEMENT, EDIT_CONTROL}
    CONTROL("Pressure", 0x0b),
    CONTROL("Filter", 0x0f),
    CONTROL("Amplitude", 0x13),
    {"Embouchure source", 0x17, 0, 98, EDIT_ELEMENT, EDIT_CONTROL},
    {"Embouchure upper depth", 0x18, -127, 127, EDIT_SIGNED_PAIR, EDIT_CONTROL},
    {"Embouchure lower depth", 0x1a, -127, 127, EDIT_SIGNED_PAIR, EDIT_CONTROL},
    {"Embouchure mode", 0x1c, 0, 1, EDIT_ELEMENT, EDIT_CONTROL},
    CONTROL("Tonguing", 0x1d),
    CONTROL("Scream", 0x21),
    CONTROL("Breath noise", 0x25),
    CONTROL("Growl", 0x29),
    CONTROL("Throat formant", 0x2d),
    CONTROL("Harmonic enhancer", 0x31),
    CONTROL("Damping", 0x35),
    CONTROL("Absorption", 0x39),
#undef CONTROL
#define PART_C(name, address, group) {name, address, -64, 63, EDIT_CENTERED_PART, group}
    PART_C("Wheel embouchure", 0x1d, EDIT_CONTROL),
    PART_C("Wheel filter", 0x1e, EDIT_CONTROL),
    PART_C("Wheel amplitude", 0x1f, EDIT_CONTROL),
    {"Wheel vibrato", 0x20, 0, 127, EDIT_PART, EDIT_CONTROL},
    {"Wheel filter LFO", 0x21, 0, 127, EDIT_PART, EDIT_CONTROL},
    PART_C("Bend filter", 0x24, EDIT_CONTROL),
    PART_C("Bend amplitude", 0x25, EDIT_CONTROL),
    {"Bend vibrato", 0x26, 0, 127, EDIT_PART, EDIT_CONTROL},
    {"Bend filter LFO", 0x27, 0, 127, EDIT_PART, EDIT_CONTROL},
    PART_C("Aftertouch embouchure", 0x46, EDIT_CONTROL),
    PART_C("Aftertouch filter", 0x47, EDIT_CONTROL),
    PART_C("Aftertouch amplitude", 0x48, EDIT_CONTROL),
    {"Aftertouch vibrato", 0x49, 0, 127, EDIT_PART, EDIT_CONTROL},
    {"Aftertouch filter LFO", 0x4a, 0, 127, EDIT_PART, EDIT_CONTROL},
    {"Assignable controller", 0x52, 0, 95, EDIT_PART, EDIT_CONTROL},
    PART_C("AC embouchure", 0x53, EDIT_CONTROL),
    PART_C("AC filter", 0x54, EDIT_CONTROL),
    PART_C("AC amplitude", 0x55, EDIT_CONTROL),
    {"AC vibrato", 0x56, 0, 127, EDIT_PART, EDIT_CONTROL},
    {"AC filter LFO", 0x57, 0, 127, EDIT_PART, EDIT_CONTROL},
#define TRIM(name, address) {name " trim source", address, 0, 98, EDIT_MISC, EDIT_CONTROL}, \
    {name " trim depth", address + 1, -64, 63, EDIT_CENTERED_MISC, EDIT_CONTROL}
    TRIM("Pressure", 3), TRIM("Embouchure", 5), TRIM("Tonguing", 7), TRIM("Scream", 9),
    TRIM("Breath noise", 11), TRIM("Growl", 13), TRIM("Throat", 15), TRIM("Harmonics", 17),
    TRIM("Damping", 19), TRIM("Absorption", 21),
#undef TRIM
    PART_C("Filter cutoff offset", 0x18, EDIT_FILTER_EG),
    PART_C("Filter resonance offset", 0x19, EDIT_FILTER_EG),
    PART_C("Filter EG depth offset", 0x69, EDIT_FILTER_EG),
    PART_C("Bass offset", 0x6a, EDIT_FILTER_EG),
    PART_C("Treble offset", 0x6b, EDIT_FILTER_EG),
    PART_C("Amp EG attack offset", 0x1a, EDIT_FILTER_EG),
    PART_C("Amp EG decay offset", 0x1b, EDIT_FILTER_EG),
    PART_C("Amp EG release offset", 0x1c, EDIT_FILTER_EG),
    PART_C("Pitch EG initial offset", 0x62, EDIT_FILTER_EG),
    PART_C("Pitch EG attack offset", 0x63, EDIT_FILTER_EG),
    PART_C("Pitch EG release level", 0x64, EDIT_FILTER_EG),
    PART_C("Pitch EG release offset", 0x65, EDIT_FILTER_EG),
    {"Amp scale breakpoint", 0x17, 0, 127, EDIT_MISC, EDIT_FILTER_EG},
    {"Amp scale depth", 0x18, -64, 63, EDIT_CENTERED_MISC, EDIT_FILTER_EG},
    {"Filter scale breakpoint", 0x19, 0, 127, EDIT_MISC, EDIT_FILTER_EG},
    {"Filter scale depth", 0x1a, -64, 63, EDIT_CENTERED_MISC, EDIT_FILTER_EG},
    PART_C("Vibrato rate offset", 0x15, EDIT_VIBRATO),
    PART_C("Vibrato depth offset", 0x16, EDIT_VIBRATO),
    PART_C("Vibrato delay offset", 0x17, EDIT_VIBRATO),
    {"Detune offset", 0x09, -128, 127, EDIT_DETUNE, EDIT_TUNING},
    PART_C("Scale C", 0x3a, EDIT_TUNING), PART_C("Scale C#", 0x3b, EDIT_TUNING),
    PART_C("Scale D", 0x3c, EDIT_TUNING), PART_C("Scale D#", 0x3d, EDIT_TUNING),
    PART_C("Scale E", 0x3e, EDIT_TUNING), PART_C("Scale F", 0x3f, EDIT_TUNING),
    PART_C("Scale F#", 0x40, EDIT_TUNING), PART_C("Scale G", 0x41, EDIT_TUNING),
    PART_C("Scale G#", 0x42, EDIT_TUNING), PART_C("Scale A", 0x43, EDIT_TUNING),
    PART_C("Scale A#", 0x44, EDIT_TUNING), PART_C("Scale B", 0x45, EDIT_TUNING),
    {"Model key pitch", 0x3eb, 0, 16383, EDIT_KEY_PITCH, EDIT_TUNING},
    {"Key detune sensitivity", 0x4eb, 0, 127, EDIT_KEY_SENSITIVITY, EDIT_TUNING},
#undef PART_C
    {"Model transpose", 0x3f, -64, 63, EDIT_SIGNED_ELEMENT, EDIT_MODEL},
    {"Noise waveform", 0x5f, 0, 22, EDIT_ELEMENT, EDIT_MODEL},
    {"Noise high-pass cutoff", 0x55, 0, 127, EDIT_ELEMENT, EDIT_MODEL},
    {"Noise low-pass cutoff", 0x5a, 0, 127, EDIT_ELEMENT, EDIT_MODEL},
    {"Pickup position mode", 0xcb, 0, 2, EDIT_ELEMENT, EDIT_MODEL},
    {"Excitation velocity level", 0x296, 0, 16, EDIT_ELEMENT, EDIT_MODEL},
    {"Excitation velocity width", 0x298, -16, 16, EDIT_SIGNED_ELEMENT, EDIT_MODEL},
    {"Filter input gain", 0x2e0, 0, 127, EDIT_ELEMENT, EDIT_MODEL},
    {"Filter balance", 0x2f0, -64, 63, EDIT_SIGNED_ELEMENT, EDIT_MODEL},
#define MODEL(name, address, max) {name, address, 0, max, EDIT_ELEMENT, EDIT_MODEL}
#define MODEL_S(name, address) {name, address, -64, 63, EDIT_SIGNED_ELEMENT, EDIT_MODEL}
    MODEL("Driver model", 0x2a0, 3), MODEL("Noise topology", 0x2a1, 5),
    MODEL("Noise key-on reset", 0x60, 1),
    MODEL("Model low key", 0x42, 127), MODEL("Model high key", 0x43, 127),
    MODEL("Random pitch depth", 0x41, 7), MODEL("Noise slit drive", 0x61, 32),
    MODEL_S("Noise control balance", 0x62), MODEL("Throat length mode", 0x63, 1),
    MODEL("Pickup polarity", 0xca, 1), MODEL("Short length mode", 0xee, 1),
    MODEL("Pipe absorption mode", 0x121, 1), MODEL("Register key opens", 0x147, 127),
    MODEL("Slit polarity", 0x16d, 1), MODEL_S("Reed aperture offset", 0x16e),
    MODEL_S("Slit feedback balance", 0x16f), MODEL("Driver startup mode", 0x17b, 1),
    MODEL("Child reed force", 0x187, 127), MODEL("Child reed displacement", 0x188, 127),
    MODEL("Child reed velocity", 0x189, 127), MODEL("Reed pitch mode", 0x18a, 1),
    MODEL("Reed glide threshold", 0x18b, 127), MODEL("Parent reed force", 0x18c, 127),
    MODEL("Parent reed output", 0x18d, 127), MODEL("Reed pressure thickness", 0x1a4, 16),
    MODEL("Reed pressure resonance", 0x1a5, 16), MODEL("Reed wide range", 0x1f4, 1),
    MODEL("Excitation velocity cutoff", 0x297, 16), MODEL("HE modulator signal", 0x2c1, 5),
    MODEL("HE modulator phase", 0x2cc, 127), MODEL("Filter mode", 0x2df, 3),
    MODEL("Filter cutoff mode", 0x2e1, 1), MODEL("Model EQ input gain", 0x2f1, 127),
    {"Post-EQ boost", 0x304, -8, 8, EDIT_SIGNED_ELEMENT, EDIT_MODEL},
    MODEL("Pressure EG level vel", 0x324, 16), MODEL("Pressure EG rate vel", 0x325, 16),
    MODEL("Pressure EG mode", 0x35c, 2), MODEL("Pitch EG level vel", 0x35d, 16),
    {"Pitch EG rate velocity", 0x35e, -16, 16, EDIT_SIGNED_ELEMENT, EDIT_MODEL}, MODEL("Pitch EG to embouchure", 0x382, 64),
    MODEL("Pitch EG to pitch", 0x383, 64), MODEL("Vibrato depth scale", 0x38e, 127),
    MODEL("Vibrato rate scale", 0x399, 16), MODEL("Growl depth scale", 0x39a, 127),
    {"Growl bias", 0x39b, -127, 127, EDIT_SIGNED_PAIR, EDIT_MODEL},
    MODEL("Amp EG level velocity", 0x3a2, 16), MODEL("Amp EG rate velocity", 0x3a3, 16),
    MODEL("Amp EG depth", 0x3c2, 127),
    {"Filter EG depth", 0x3c3, -127, 127, EDIT_SIGNED_PAIR, EDIT_MODEL},
#define MODEL_EQ(n, a) MODEL("Model EQ " #n " freq", a, 127), MODEL("Model EQ " #n " Q", a + 1, 127), \
    MODEL_S("Model EQ " #n " gain", a + 2)
    MODEL_EQ(1, 0x305), MODEL_EQ(2, 0x308), MODEL_EQ(3, 0x30b), MODEL_EQ(4, 0x30e), MODEL_EQ(5, 0x311),
#undef MODEL_EQ
    {"Transition timing", FMPM_MODEL_TRANSITION_TIMING, 0, 1, EDIT_MODEL_OPTION, EDIT_MODEL},
    MODEL("Crossfade speed", 0x46, 96), MODEL("Interpolation speed", 0x47, 50),
    {"String Resonator", FMPM_MODEL_RESONATOR, 0, 1, EDIT_MODEL_OPTION, EDIT_MODEL},
    MODEL("Resonator input gain", 0x315, 127),
    {"Resonator Delay 1", 0x316, 0, 1023, EDIT_DELAY_LENGTH, EDIT_MODEL},
    {"Resonator Delay 2", 0x318, 0, 1023, EDIT_DELAY_LENGTH, EDIT_MODEL},
    {"Resonator Delay 3", 0x31a, 0, 1023, EDIT_DELAY_LENGTH, EDIT_MODEL},
    {"Resonator Delay 4", 0x31c, 0, 1023, EDIT_DELAY_LENGTH, EDIT_MODEL},
    MODEL("Resonator decay", 0x31e, 127), MODEL("Resonator LP cutoff", 0x31f, 127),
    MODEL_S("Resonator coupling", 0x320),
    {"Resonator phase", 0x321, -16, 16, EDIT_SIGNED_ELEMENT, EDIT_MODEL},
    MODEL("Resonator wet", 0x322, 127), MODEL("Resonator dry", 0x323, 127),
#undef MODEL_S
#undef MODEL

    /* Persist the model's curve bases in the original Element record. */
    {"Filter cutoff base", 0x2e2, 0, 127, EDIT_CUTOFF, EDIT_FILTER_EG},
    {"Amp attack rate base", 0x3a4, 0, 127, EDIT_ELEMENT, EDIT_FILTER_EG},
    {"Amp decay 1 rate base", 0x3ae, 0, 127, EDIT_ELEMENT, EDIT_FILTER_EG},
    {"Amp decay 2 rate base", 0x3b3, 0, 127, EDIT_ELEMENT, EDIT_FILTER_EG},
    {"Amp sustain base", 0x3b8, 0, 127, EDIT_ELEMENT, EDIT_FILTER_EG},
    {"Amp release rate base", 0x3bd, 0, 127, EDIT_ELEMENT, EDIT_FILTER_EG},
    {"Pitch attack rate base", 0x369, 0, 127, EDIT_ELEMENT, EDIT_FILTER_EG},
    {"Pitch release rate base", 0x378, 0, 127, EDIT_ELEMENT, EDIT_FILTER_EG},
    {"Vibrato rate base", 0x394, 0, 127, EDIT_ELEMENT, EDIT_VIBRATO},
    {"Vibrato depth base", 0x389, 0, 127, EDIT_ELEMENT, EDIT_VIBRATO},
    {"Vibrato delay base", 0x384, 0, 127, EDIT_ELEMENT, EDIT_VIBRATO},
    {"Vibrato to pitch", 0x38f, 0, 127, EDIT_ELEMENT, EDIT_VIBRATO},
    {"Vibrato to embouchure", 0x390, 0, 127, EDIT_ELEMENT, EDIT_VIBRATO},
    {"Vibrato to pressure", 0x391, 0, 127, EDIT_ELEMENT, EDIT_VIBRATO},
    {"Vibrato bias", 0x392, -127, 127, EDIT_SIGNED_PAIR, EDIT_VIBRATO},

#define EFFECT_INFO(name, address, group) {name, address, 0, 0, EDIT_EFFECT_INFO, group}
#define MIX_EFFECT(name, address, group) {name, address, 0, 127, EDIT_EFFECT, group}
    EFFECT_INFO("Type", 0, EDIT_REVERB),
    {"Reverb send", 0x13, 0, 127, EDIT_PART, EDIT_REVERB},
    MIX_EFFECT("Reverb return", 12, EDIT_REVERB),
    MIX_EFFECT("Reverb pan", 13, EDIT_REVERB),
    EFFECT_INFO("Type", 20, EDIT_CHORUS),
    {"Chorus send", 0x12, 0, 127, EDIT_PART, EDIT_CHORUS},
    MIX_EFFECT("Chorus return", 32, EDIT_CHORUS),
    MIX_EFFECT("Chorus pan", 33, EDIT_CHORUS),
    MIX_EFFECT("Chorus to reverb", 34, EDIT_CHORUS),
#if FMPM_FACTORY_MODULATION && FMPM_CUSTOM_EFFECTS
    MIX_EFFECT("LFO rate", 22, EDIT_CHORUS),
#endif
    EFFECT_INFO("Type", 41, EDIT_VARIATION),
    {"Connection", 67, 0, 1, EDIT_EFFECT_ROUTE, EDIT_VARIATION},
    {"Assignment", 68, 0, 1, EDIT_EFFECT_ROUTE, EDIT_VARIATION},
    {"Variation send", 0x14, 0, 127, EDIT_PART, EDIT_VARIATION},
    MIX_EFFECT("Variation return", 63, EDIT_VARIATION),
    MIX_EFFECT("Variation pan", 64, EDIT_VARIATION),
    MIX_EFFECT("Variation to reverb", 65, EDIT_VARIATION),
    MIX_EFFECT("Variation to chorus", 66, EDIT_VARIATION),
    EFFECT_INFO("Type", 80, EDIT_DISTORTION),
    {"Assignment", 92, 0, 1, EDIT_EFFECT_ROUTE, EDIT_DISTORTION},
    {"EQ low gain (dB)", 82, -12, 12, EDIT_EQ, EDIT_DISTORTION},
    {"EQ mid gain (dB)", 84, -12, 12, EDIT_EQ, EDIT_DISTORTION},
    {"EQ high gain (dB)", 86, -12, 12, EDIT_EQ, EDIT_DISTORTION},
#define FX_EQ(name, address, minimum, maximum, kind, group) {name, address, minimum, maximum, kind, group}
#define EQ_FIELDS(kind, group, low, mid_freq, mid, width, high, low_freq, high_freq) \
    FX_EQ("EQ low frequency", low_freq, 4, 40, kind, group), \
    FX_EQ("EQ mid frequency", mid_freq, 14, 54, kind, group), \
    FX_EQ("EQ high frequency", high_freq, 28, 58, kind, group), \
    FX_EQ("EQ mid width", width, 10, 120, kind, group), \
    FX_EQ("EQ low gain (dB)", low, -12, 12, kind, group), \
    FX_EQ("EQ mid gain (dB)", mid, -12, 12, kind, group), \
    FX_EQ("EQ high gain (dB)", high, -12, 12, kind, group)
    FX_EQ("EQ low frequency", 87, 4, 40, EDIT_EQ, EDIT_DISTORTION),
    FX_EQ("EQ mid frequency", 83, 14, 54, EDIT_EQ, EDIT_DISTORTION),
    FX_EQ("EQ high frequency", 88, 28, 58, EDIT_EQ, EDIT_DISTORTION),
    FX_EQ("EQ mid width", 85, 10, 120, EDIT_EQ, EDIT_DISTORTION),
    EQ_FIELDS(EDIT_VARIATION_EQ, EDIT_VARIATION, 44, 46, 48, 50, 52, 54, 56),
    EQ_FIELDS(EDIT_STEREO_EQ, EDIT_VARIATION, 46, 74, 75, 76, 50, 44, 48),
#if FMPM_FACTORY_COMPRESSOR && FMPM_CUSTOM_EFFECTS
    {"Compressor attack", 44, 0, 19, EDIT_COMPRESSOR, EDIT_VARIATION},
    {"Compressor release", 46, 0, 67, EDIT_COMPRESSOR, EDIT_VARIATION},
    {"Compressor threshold", 48, 79, 121, EDIT_COMPRESSOR, EDIT_VARIATION},
    {"Compressor output", 52, 0, 127, EDIT_COMPRESSOR, EDIT_VARIATION},
#endif
#if FMPM_FACTORY_AURAL_EXCITER && FMPM_CUSTOM_EFFECTS
    {"Exciter drive", 46, 0, 127, EDIT_EXCITER, EDIT_VARIATION},
    {"Exciter mix", 48, 0, 127, EDIT_EXCITER, EDIT_VARIATION},
#endif
#if FMPM_FACTORY_TREMOLO && FMPM_CUSTOM_EFFECTS
    {"Tremolo LFO rate", 44, 0, 127, EDIT_TREMOLO, EDIT_VARIATION},
#endif
#if FMPM_FACTORY_SOFTWARE_DRIVE && FMPM_CUSTOM_EFFECTS
    {"Drive", 82, 0, 127, EDIT_MONO_DRIVE, EDIT_DISTORTION},
    {"Output level", 86, 0, 127, EDIT_MONO_DRIVE, EDIT_DISTORTION},
    {"Dry / Wet", 91, -63, 63, EDIT_MONO_DRIVE, EDIT_DISTORTION},
    {"Drive", 44, 0, 127, EDIT_VARIATION_DRIVE, EDIT_VARIATION},
    {"Output level", 52, 0, 127, EDIT_VARIATION_DRIVE, EDIT_VARIATION},
#endif
#if FMPM_FACTORY_SOFTWARE_AMP && FMPM_CUSTOM_EFFECTS
    {"Drive", 44, 0, 127, EDIT_AMP, EDIT_VARIATION},
    {"Output level", 50, 0, 127, EDIT_AMP, EDIT_VARIATION},
#endif
#if FMPM_CUSTOM_EFFECTS && (FMPM_FACTORY_SOFTWARE_DRIVE || FMPM_FACTORY_SOFTWARE_AMP)
    {"Dry / Wet", 62, -63, 63, EDIT_DRIVE_MIX, EDIT_VARIATION},
#endif
#if FMPM_FACTORY_DELAY && FMPM_CUSTOM_EFFECTS
    {"Left delay (0.1 ms)", 43, 1, 7150, EDIT_DELAY_TAP, EDIT_VARIATION},
    {"Right delay (0.1 ms)", 45, 1, 7150, EDIT_DELAY_TAP, EDIT_VARIATION},
    {"Center delay (0.1 ms)", 47, 1, 7150, EDIT_DELAY_LCR_TAP, EDIT_VARIATION},
    {"Feedback delay (0.1 ms)", 49, 1, 7150, EDIT_DELAY_LCR_TAP, EDIT_VARIATION},
    {"Feedback delay 1 (0.1 ms)", 47, 1, 7150, EDIT_DELAY_LR_TAP, EDIT_VARIATION},
    {"Feedback delay 2 (0.1 ms)", 49, 1, 7150, EDIT_DELAY_LR_TAP, EDIT_VARIATION},
    {"Feedback level", 52, -63, 63, EDIT_DELAY_LCR, EDIT_VARIATION},
    {"Feedback level", 52, -63, 63, EDIT_DELAY_LR, EDIT_VARIATION},
    {"Center level", 54, 0, 127, EDIT_DELAY_LCR, EDIT_VARIATION},
    {"High damping", 56, 1, 10, EDIT_DELAY_LCR, EDIT_VARIATION},
    {"High damping", 54, 1, 10, EDIT_DELAY_LR, EDIT_VARIATION},
    {"Dry / Wet", 62, -63, 63, EDIT_DELAY_COMMON, EDIT_VARIATION},
    {"High-pass cutoff", 74, 0, 52, EDIT_DELAY_COMMON, EDIT_VARIATION},
    {"Low-pass cutoff", 75, 34, 60, EDIT_DELAY_COMMON, EDIT_VARIATION},
#if FMPM_FACTORY_STEREO_DELAY
    {"Right delay (0.1 ms)", 47, 1, 3550, EDIT_ECHO_TAP, EDIT_VARIATION},
    {"Left delay 2 (0.1 ms)", 53, 1, 3550, EDIT_ECHO_TAP, EDIT_VARIATION},
    {"Right delay 2 (0.1 ms)", 55, 1, 3550, EDIT_ECHO_TAP, EDIT_VARIATION},
    {"Left feedback", 46, -63, 63, EDIT_ECHO, EDIT_VARIATION},
    {"Right feedback", 50, -63, 63, EDIT_ECHO, EDIT_VARIATION},
    {"Delay 2 level", 58, 0, 127, EDIT_ECHO, EDIT_VARIATION},
    {"Feedback level", 48, -63, 63, EDIT_CROSS, EDIT_VARIATION},
    {"Input", 50, 0, 2, EDIT_CROSS, EDIT_VARIATION},
    {"High damping", 52, 1, 10, EDIT_STEREO_DELAY, EDIT_VARIATION},
#endif
#endif
#undef EQ_FIELDS
#undef FX_EQ
#undef EFFECT_INFO
#undef MIX_EFFECT
};

enum { FMPM_EDITOR_FIELD_COUNT = sizeof(fmpm_editor_parameters) / sizeof(fmpm_editor_parameters[0]) };
_Static_assert(FMPM_EDITOR_FIELD_COUNT <= UINT16_MAX, "Editor field index must fit in two bytes");

static unsigned fmpm_menu_step(int item, int step, int count)
{
    return (item + step % count + count) % count;
}

static uint8_t *fmpm_editor_record(void)
{
    return fmpm_editor.dest_bank == FMPM_INTERNAL_BANK ? fmpm_internal_draft.common :
        fmpm_custom_pending[fmpm_editor.slot].record;
}

static uint8_t *fmpm_editor_element(void)
{
    return fmpm_editor.dest_bank == FMPM_INTERNAL_BANK ? fmpm_internal_draft.controls :
        fmpm_editor_record() + FMPM_PATCH_COMMON_BYTES;
}

static uint8_t *fmpm_editor_name(unsigned length)
{
    return length == 8 ? fmpm_editor_record() : fmpm_editor_element();
}

static uint8_t *fmpm_editor_effect(unsigned offset)
{
    const struct fmpm_preset_tables *tables = &factory_tables.typed.presets;
    uint8_t *record = fmpm_editor_record() + sizeof(tables->header_map) + sizeof(tables->part_map);
    for (unsigned i = 0; i < sizeof(tables->effects_map); ++i)
        if (tables->effects_map[i] == offset)
            return record + i;
    record += sizeof(tables->effects_map);
    for (unsigned i = 0; i < sizeof(tables->extra_effects_map); ++i)
        if (tables->extra_effects_map[i] == offset)
            return record + i;
    return NULL;
}

static uint8_t *fmpm_editor_part(unsigned address)
{
    const struct fmpm_preset_tables *tables = &factory_tables.typed.presets;
    uint8_t *record = fmpm_editor_record() + sizeof(tables->header_map);
    for (unsigned i = 0; i < sizeof(tables->part_map); ++i)
        if (tables->part_map[i] == address)
            return record + i;
    return fmpm_voice_override_part(&fmpm_editor.overrides, address);
}

static uint8_t *fmpm_editor_value(const struct fmpm_editor_parameter *parameter)
{
    unsigned address = parameter->address;
    switch (parameter->format) {
    case EDIT_KEY_PITCH: return fmpm_editor_element() + address + 2u * fmpm_editor.key;
    case EDIT_KEY_SENSITIVITY: return fmpm_editor_element() + address + fmpm_editor.key;
    case EDIT_MISC: case EDIT_CENTERED_MISC: return &fmpm_editor.overrides.misc[address - 3];
    case EDIT_HEADER: return fmpm_editor_record() + address;
    case EDIT_NAME: return fmpm_editor_name(address) + fmpm_editor.name_position % address;
    case EDIT_MODEL_OPTION: return &fmpm_editor.overrides.model_options;
    default:
        if (parameter->format >= EDIT_ELEMENT)
            return fmpm_editor_element() + address;
        if (parameter->format >= EDIT_EFFECT)
            return fmpm_editor_effect(address);
        return fmpm_editor_part(address);
    }
}

static bool fmpm_editor_field_visible(const struct fmpm_editor_parameter *parameter)
{
    if (fmpm_editor.dest_bank == FMPM_INTERNAL_BANK &&
        (parameter->format == EDIT_MODEL_OPTION ||
         (parameter->format >= EDIT_ELEMENT && parameter->address >= FMPM_INTERNAL_CONTROLS)))
        return false;
#if FMPM_FACTORY_MODULATION && FMPM_CUSTOM_EFFECTS
    if (parameter->group == EDIT_CHORUS && parameter->format == EDIT_EFFECT && parameter->address == 22) {
        unsigned type = *fmpm_editor_effect(20);
        return type >= 65 && type <= 67;
    }
#endif
    if ((parameter->format == EDIT_MODEL_OPTION && parameter->address == FMPM_MODEL_RESONATOR) ||
        (parameter->group == EDIT_MODEL && parameter->address >= 0x315 && parameter->address <= 0x323))
        return (fmpm_editor_element()[0x2a0] & 1) != 0;
    if (parameter->format == EDIT_EQ)
        return *fmpm_editor_effect(80) == 76 && *fmpm_editor_effect(81) == 0 && *fmpm_editor_effect(92) == 0;
    if (parameter->format == EDIT_VARIATION_EQ)
        return *fmpm_editor_effect(41) == 76 && *fmpm_editor_effect(67) == 0 && *fmpm_editor_effect(68) == 0;
    if (parameter->format == EDIT_STEREO_EQ)
        return *fmpm_editor_effect(41) == 77 && *fmpm_editor_effect(42) == 0 &&
            *fmpm_editor_effect(67) <= 1 && *fmpm_editor_effect(68) == 0;
#if FMPM_FACTORY_COMPRESSOR && FMPM_CUSTOM_EFFECTS
    if (parameter->format == EDIT_COMPRESSOR)
        return *fmpm_editor_effect(41) == 83 && *fmpm_editor_effect(42) == 0;
#endif
#if FMPM_FACTORY_AURAL_EXCITER && FMPM_CUSTOM_EFFECTS
    if (parameter->format == EDIT_EXCITER)
        return *fmpm_editor_effect(41) == 81 && *fmpm_editor_effect(42) == 0;
#endif
#if FMPM_FACTORY_TREMOLO && FMPM_CUSTOM_EFFECTS
    if (parameter->format == EDIT_TREMOLO)
        return *fmpm_editor_effect(41) == 70 && *fmpm_editor_effect(42) == 0;
#endif
#if FMPM_FACTORY_SOFTWARE_DRIVE && FMPM_CUSTOM_EFFECTS
    if (parameter->format == EDIT_MONO_DRIVE)
        return (*fmpm_editor_effect(80) == 73 || *fmpm_editor_effect(80) == 74) &&
            *fmpm_editor_effect(81) == 0 && *fmpm_editor_effect(92) == 0;
    if (parameter->format == EDIT_VARIATION_DRIVE)
        return (*fmpm_editor_effect(41) == 73 || *fmpm_editor_effect(41) == 74) &&
            *fmpm_editor_effect(42) == 0 && *fmpm_editor_effect(67) == 0 && *fmpm_editor_effect(68) == 0;
#endif
#if FMPM_FACTORY_SOFTWARE_AMP && FMPM_CUSTOM_EFFECTS
    if (parameter->format == EDIT_AMP)
        return *fmpm_editor_effect(41) == 75 && *fmpm_editor_effect(42) == 0;
#endif
#if FMPM_CUSTOM_EFFECTS && (FMPM_FACTORY_SOFTWARE_DRIVE || FMPM_FACTORY_SOFTWARE_AMP)
    if (parameter->format == EDIT_DRIVE_MIX) {
        unsigned type = *fmpm_editor_effect(41);
        return type >= 73 && type <= 75 && *fmpm_editor_effect(42) == 0 &&
            *fmpm_editor_effect(67) == 0 && *fmpm_editor_effect(68) == 0;
    }
#endif
#if FMPM_FACTORY_DELAY && FMPM_CUSTOM_EFFECTS
    if (parameter->format >= EDIT_DELAY_COMMON && parameter->format <= EDIT_ECHO_TAP) {
        unsigned type = *fmpm_editor_effect(41);
        unsigned last = FMPM_DELAY_LR;
#if FMPM_FACTORY_STEREO_DELAY
        last = FMPM_DELAY_CROSS;
#endif
        if (*fmpm_editor_effect(42) || type < FMPM_DELAY_LCR || type > last)
            return false;
        if (parameter->format == EDIT_DELAY_LCR || parameter->format == EDIT_DELAY_LCR_TAP)
            return type == FMPM_DELAY_LCR;
        if (parameter->format == EDIT_DELAY_LR || parameter->format == EDIT_DELAY_LR_TAP)
            return type == FMPM_DELAY_LR;
        if (parameter->format == EDIT_ECHO || parameter->format == EDIT_ECHO_TAP)
            return type == FMPM_DELAY_ECHO;
        if (parameter->format == EDIT_CROSS)
            return type == FMPM_DELAY_CROSS;
        if (parameter->format == EDIT_STEREO_DELAY)
            return type >= FMPM_DELAY_ECHO;
        if (parameter->format == EDIT_DELAY_TAP && parameter->address == 45 && type == FMPM_DELAY_ECHO)
            return false;
        if (parameter->address == 62)
            return *fmpm_editor_effect(67) == 0;
    }
#endif
    if (parameter->group == EDIT_VARIATION) {
        if (parameter->format == EDIT_PART || parameter->address == 63 || parameter->address == 64)
            return *fmpm_editor_effect(67) == 1;
        if (parameter->address == 68)
            return *fmpm_editor_effect(67) == 0;
    }
    return true;
}

static unsigned fmpm_editor_field_at(unsigned group, unsigned field, int step)
{
    unsigned count = 0, current = 0;
    for (unsigned i = 0; i < FMPM_EDITOR_FIELD_COUNT; ++i) {
        const struct fmpm_editor_parameter *parameter = &fmpm_editor_parameters[i];
        if (parameter->group == group && fmpm_editor_field_visible(parameter)) {
            if (i == field)
                current = count;
            ++count;
        }
    }
    unsigned chosen = fmpm_menu_step((int)current, step, (int)count);
    for (unsigned i = 0; i < FMPM_EDITOR_FIELD_COUNT; ++i) {
        const struct fmpm_editor_parameter *parameter = &fmpm_editor_parameters[i];
        if (parameter->group == group && fmpm_editor_field_visible(parameter) && chosen-- == 0)
            return i;
    }
    return field;
}

static bool fmpm_editor_signed_element(const struct fmpm_editor_parameter *parameter)
{
    return parameter->format == EDIT_SIGNED_ELEMENT ||
        (parameter->format == EDIT_CUTOFF && fmpm_editor_record()[FMPM_PATCH_BYTES - FMPM_ELEMENT_BYTES + 0x2e1] == 1);
}

static bool fmpm_editor_centered(const struct fmpm_editor_parameter *parameter)
{
    return parameter->format == EDIT_CENTERED_PART || parameter->format == EDIT_CENTERED_MISC ||
        ((parameter->format == EDIT_DRIVE_MIX || parameter->format == EDIT_MONO_DRIVE) && parameter->minimum < 0) ||
        (parameter->format >= EDIT_DELAY_COMMON && parameter->format <= EDIT_CROSS && parameter->minimum < 0) ||
        (parameter->format >= EDIT_EQ && parameter->format <= EDIT_STEREO_EQ && parameter->minimum < 0);
}

static bool fmpm_editor_pair(const struct fmpm_editor_parameter *parameter)
{
    return parameter->format == EDIT_KEY_PITCH || parameter->format == EDIT_DELAY_LENGTH ||
        (parameter->format >= EDIT_DELAY_TAP && parameter->format <= EDIT_ECHO_TAP);
}

static bool fmpm_editor_route_editable(const struct fmpm_editor_parameter *parameter)
{
    const unsigned type = *fmpm_editor_effect(parameter->address == 92 ? 80 : 41);
#if FMPM_FACTORY_DELAY && FMPM_CUSTOM_EFFECTS
    if (parameter->address != 92 && (type == FMPM_DELAY_LCR || type == FMPM_DELAY_LR))
        return true;
#if FMPM_FACTORY_STEREO_DELAY
    if (parameter->address != 92 && (type == FMPM_DELAY_ECHO || type == FMPM_DELAY_CROSS))
        return true;
#endif
#endif
    return parameter->address == 67 ? type == 77 : type == 76 || type == 77;
}

static int fmpm_editor_number(const struct fmpm_editor_parameter *parameter, const uint8_t *raw)
{
    if (parameter->format == EDIT_MODEL_OPTION)
        return (*raw & parameter->address) != 0;
    if (parameter->format == EDIT_SIGNED_PAIR)
        return fmpm_signed8((uint8_t)((raw[0] & 1u) * 128u + raw[1]));
    if (parameter->format == EDIT_DETUNE)
        return (raw[0] & 15) * 16 + (raw[1] & 15) - 128;
    if (fmpm_editor_pair(parameter))
        return (raw[0] & 127) * 128 + (raw[1] & 127);
    if (fmpm_editor_centered(parameter))
        return (int)*raw - 64;
    if (fmpm_editor_signed_element(parameter))
        return fmpm_signed7(*raw);
    return *raw;
}

#if FMPM_FACTORY_REVERB || FMPM_FACTORY_EQ
static void fmpm_editor_effect_type(unsigned group, int step);
#endif

static void fmpm_editor_change(int step)
{
    const struct fmpm_editor_parameter *parameter = &fmpm_editor_parameters[fmpm_editor.field];
    uint8_t *raw = fmpm_editor_value(parameter);
    if (!raw || !step)
        return;
    if (parameter->format == EDIT_EFFECT_INFO) {
#if FMPM_FACTORY_REVERB || FMPM_FACTORY_EQ
        fmpm_editor_effect_type(parameter->group, step);
#endif
        return;
    }
    if (parameter->format == EDIT_EFFECT_ROUTE) {
        if (fmpm_editor_route_editable(parameter)) {
            uint8_t next = step > 0 ? (parameter->address == 67 ? 1 : 127) : 0;
            if (*raw != next) {
                *raw = next;
                fmpm_editor.changed = fmpm_editor.preview_pending = true;
            }
        }
        return;
    }
    int previous = fmpm_editor_number(parameter, raw);
    bool signed_cutoff = parameter->format == EDIT_CUTOFF && fmpm_editor_signed_element(parameter);
    int maximum = signed_cutoff ? 63 : parameter->maximum;
#if FMPM_FACTORY_STEREO_DELAY && FMPM_CUSTOM_EFFECTS
    if (parameter->format == EDIT_DELAY_TAP && *fmpm_editor_effect(41) >= FMPM_DELAY_ECHO)
        maximum = 3550;
#endif
    int value = clamp(previous + clamp(step, -4096, 4096),
                      signed_cutoff ? -64 : parameter->minimum, maximum);
    if (value == previous)
        return;
    if (parameter->format == EDIT_MODEL_OPTION) {
        *raw = (uint8_t)((*raw & ~parameter->address) | (value ? parameter->address : 0));
        fmpm_editor.changed = fmpm_editor.preview_pending = true;
        return;
    }
    if ((parameter->format == EDIT_PART && (parameter->address == 0x0f || parameter->address == 0x10)) ||
        (parameter->format == EDIT_ELEMENT && (parameter->address == 0x42 || parameter->address == 0x43))) {
        bool high = parameter->address == 0x10 || parameter->address == 0x43;
        uint8_t *other = high ? raw - 1 : raw + 1;
        if ((high && value < *other) || (!high && value > *other))
            *other = (uint8_t)value;
    }
    if (fmpm_editor_centered(parameter))
        value += 64;
    if (parameter->format == EDIT_DETUNE) {
        value += 128;
        *raw++ = (uint8_t)(value >> 4);
        value &= 15;
    } else if (fmpm_editor_pair(parameter)) {
        *raw++ = (uint8_t)(value >> 7);
    } else if (parameter->format == EDIT_SIGNED_PAIR) {
        raw[0] = (uint8_t)value >> 7;
        ++raw;
    }
    *raw = (uint8_t)(value & 127);
    if (parameter->group == EDIT_MODEL) {
        if (parameter->address >= 0x315 && parameter->address <= 0x323)
            fmpm_editor.overrides.model_options |= FMPM_MODEL_RESONATOR;
        if (parameter->address == 0x46 || parameter->address == 0x47)
            fmpm_editor.overrides.model_options |= FMPM_MODEL_TRANSITION_TIMING;
    }
    fmpm_editor.changed = true;
    fmpm_editor.preview_pending = true;
}

static void fmpm_editor_set_phase(unsigned phase)
{
    fmpm_editor.phase = (uint8_t)phase;
    fmpm_ui.redraw = true;
}

static const char *const fmpm_curve_names[FMPM_CURVE_GROUPS] = {
    "Noise level", "Noise high-pass", "Noise low-pass", "Throat length", "Throat intensity",
    "Throat signal amount", "Throat high-pass", "Throat low-pass", "Driver output mix", "Pipe output mix",
    "Pickup level", "Pickup position", "Amplitude key level", "Pipe short length", "Pipe absorption",
    "Pipe damping decay", "Pipe low/high balance", "Driver pressure gain", "Pressure to reed", "Driver Graham function",
    "Driver output level", "Parent reed cutoff", "Lip collision", "Slit aperture", "Mouthpiece narrowness",
    "Reed flexibility", "Child reed resonance", "Child resonance amount", "Beat amount", "Beat high-frequency",
    "Excitation to pipe", "Excitation to reed", "Excitation low-pass", "Excitation pulse width", "HE carrier high-pass",
    "HE carrier drive", "HE carrier level", "HE modulator high-pass", "HE modulator drive", "HE modulator index",
    "HE balance", "Filter cutoff", "Filter resonance", "Model EQ high-pass", "Model EQ low-pass",
    "Pressure attack rate", "Pressure first level", "Pressure peak rate", "Pressure decay rate", "Pressure sustain",
    "Pressure release rate", "Pitch EG hold", "Pitch EG initial", "Pitch EG attack", "Pitch EG peak",
    "Pitch EG decay", "Pitch EG release rate", "Pitch EG release level", "Vibrato delay", "Vibrato depth",
    "Vibrato speed", "Growl speed", "Amp EG attack", "Amp EG first level", "Amp EG peak rate",
    "Amp EG decay", "Amp EG sustain", "Amp EG release", "Pitch compensation",
};

static bool fmpm_editor_curve(int value_step, int key_step, struct fmpm_curve_edit *view)
{
    return fmpm_preset_edit_curve(fmpm_editor_element(), &factory_tables.typed.presets,
                                  fmpm_editor.curve, fmpm_editor.curve_lane, fmpm_editor.curve_point,
                                  value_step, key_step, view);
}

#if FMPM_FACTORY_REVERB || FMPM_FACTORY_EQ
_Static_assert(FMPM_CAPTURE_COUNT <= UINT8_MAX, "FX setup number fits in a byte");

static unsigned fmpm_editor_current_profile(void)
{
    uint8_t effects[104] = {0};
    for (unsigned i = 0; i < sizeof(effects); ++i) {
        const uint8_t *value = fmpm_editor_effect(i);
        if (value)
            effects[i] = *value;
    }
    return fmpm_capture_profile(effects);
}

static void fmpm_editor_copy_block(unsigned stage, unsigned row)
{
    const struct fmpm_capture_block *block = &fmpm_capture_blocks[stage];
    const uint8_t *values = block->data + row * block->width;
    for (unsigned i = 0; i < block->width; ++i) {
        uint8_t *raw = fmpm_editor_effect(block->start + i);
        if (raw)
            *raw = values[i];
    }
}

static unsigned fmpm_effect_type(const uint8_t *block)
{
    return block[0] * 128u + block[1];
}

static void fmpm_editor_effect_type(unsigned group, int step)
{
    unsigned stage = group - EDIT_REVERB;
    const struct fmpm_capture_block *block = &fmpm_capture_blocks[stage];
    unsigned initial = *fmpm_editor_effect(block->start) * 128u + *fmpm_editor_effect(block->start + 1);
    unsigned type = initial, row = 0;
    const int direction = step > 0 ? 1 : -1;
    for (step = clamp(step, -(int)block->count, block->count); step; step -= direction) {
        unsigned distance = 16384;
        for (unsigned i = 0; i < block->count; ++i) {
            unsigned candidate = fmpm_effect_type(block->data + i * block->width);
            unsigned gap = (unsigned)(direction * ((int)candidate - (int)type)) & 16383u;
            if (gap && gap < distance) {
                distance = gap;
                row = i;
            }
        }
        type = fmpm_effect_type(block->data + row * block->width);
    }
    if (type != initial) {
        fmpm_editor_copy_block(stage, row);
        fmpm_editor.changed = fmpm_editor.preview_pending = true;
    }
}

static void fmpm_editor_select_profile(int step)
{
    unsigned current = fmpm_editor.effect_profile;
    int index = current ? (int)current - 1 : (step > 0 ? -1 : 0);
    unsigned profile = fmpm_menu_step(index, step, FMPM_CAPTURE_COUNT);
    if (profile + 1 == current)
        return;
    for (unsigned stage = 0; stage < FMPM_CAPTURE_BLOCKS; ++stage)
        fmpm_editor_copy_block(stage, captured_profiles[profile][stage]);
    fmpm_editor.effect_profile = (uint8_t)(profile + 1);
    fmpm_editor.changed = fmpm_editor.preview_pending = true;
}
#endif

static void fmpm_editor_close(void)
{
    fmpm_editor_set_phase(VOICE_EDITOR_CLOSED);
    fmpm_ui.page = FMPM_HOME;
}

static void fmpm_editor_stage_save(void)
{
    fmpm_editor_set_phase(VOICE_EDITOR_SAVING);
    if (fmpm_editor.dest_bank == FMPM_INTERNAL_BANK)
        fmpm_internal_draft.overrides = fmpm_editor.overrides;
    else
        fmpm_custom_ready |= (uint8_t)(1u << fmpm_editor.slot);
}

static void fmpm_editor_save_draft(void)
{
    if (fmpm_editor.preview_pending || fmpm_editor.preview_failed)
        fmpm_editor_set_phase(VOICE_EDITOR_VALIDATING);
    else
        fmpm_editor_stage_save();
}

static void fmpm_editor_open_group(void)
{
    if (fmpm_editor.group == EDIT_CURVES) {
        fmpm_editor.curve_point = fmpm_editor.curve_lane = 0;
#if FMPM_FACTORY_REVERB || FMPM_FACTORY_EQ
    } else if (fmpm_editor.group == EDIT_FX_PROFILE) {
        fmpm_editor.effect_profile = (uint8_t)fmpm_editor_current_profile();
#endif
    } else {
        fmpm_editor.field = (uint16_t)fmpm_editor_field_at(fmpm_editor.group, UINT16_MAX, 0);
    }
    fmpm_editor_set_phase(VOICE_EDITOR_FIELDS);
}

static void fmpm_editor_enter_draft(void)
{
    if (fmpm_editor.menu_entry)
        fmpm_editor_set_phase(VOICE_EDITOR_MENU);
    else
        fmpm_editor_open_group();
}

static int fmpm_editor_shortcut(uint32_t pressed)
{
    if (pressed & (1u << B_FX))
        return EDIT_REVERB;
    if (pressed & (1u << B_ENV))
        return EDIT_FILTER_EG;
    if (pressed & (1u << B_LFO))
        return EDIT_VIBRATO;
    if (pressed & (1u << B_EDIT))
        return EDIT_CONTROL;
    return -1;
}

static bool fmpm_editor_select_slot(void)
{
    uint8_t slot = fmpm_editor.slot;
    bool internal = fmpm_editor.dest_bank == FMPM_INTERNAL_BANK;
    bool existing = internal || fmpm_custom_slots[slot] != NULL;
    unsigned revision = internal ? 0 : fmpm_custom_revision[slot];
    if (existing && fmpm_editor.copy &&
        (!fmpm_editor.replace_confirmed || fmpm_editor.confirmed_revision != revision)) {
        fmpm_editor.replace_confirmed = true;
        fmpm_editor.confirmed_revision = (uint16_t)revision;
        return false;
    }
    if (!internal && ((fmpm_custom_ready & (1u << slot)) || fmpm_custom_pending[slot].received)) {
        fmpm_editor.import_busy = true;
        return false;
    }
    fmpm_editor_set_phase(VOICE_EDITOR_LOADING);
    return true;
}

static bool fmpm_editor_buttons(uint32_t pressed)
{
    const uint32_t save = 1u << B_SAVE, enter = 1u << B_SEL, home = 1u << B_HOME;
    const uint32_t menus = (1u << B_EDIT) | (1u << B_FX);
    int shortcut = fmpm_editor_shortcut(pressed);
    if (fmpm_ui.page != FMPM_VOICE_EDITOR) {
        bool copy = fmpm_ui.page == FMPM_HOME && (pressed & save);
        if (pressed & home || (!copy && shortcut < 0))
            return false;
        uint32_t lock = plat_lock();
        unsigned source = fmpm_display.bank;
        bool writable = source == FMPM_CUSTOM_BANK || source == FMPM_INTERNAL_BANK;
        fmpm_editor = (struct fmpm_voice_editor){
            .source_bank = (uint8_t)source, .source_program = fmpm_display.program,
            .dest_bank = source == FMPM_INTERNAL_BANK ? FMPM_INTERNAL_BANK : FMPM_CUSTOM_BANK,
            .copy = copy || !writable,
            .group = shortcut < 0 ? EDIT_VOICE : (uint8_t)shortcut,
            .menu_entry = (pressed & menus) != 0,
            .key = 60,
        };
        memcpy(fmpm_editor.name, (const char *)fmpm_display.name, sizeof(fmpm_editor.name));
        fmpm_ui.page = FMPM_VOICE_EDITOR;
        fmpm_ui.custom_result = FMPM_SAVE_READY;
        fmpm_editor_set_phase(VOICE_EDITOR_DESTINATION);
        if (fmpm_editor.copy && fmpm_editor.dest_bank == FMPM_CUSTOM_BANK) {
            for (unsigned i = 0; i < FMPM_CUSTOM_SLOTS; ++i)
                if (!fmpm_custom_slots[i]) {
                    fmpm_editor.slot = (uint8_t)i;
                    break;
                }
        } else {
            fmpm_editor.slot = fmpm_editor.source_program;
            if (!fmpm_editor.copy)
                fmpm_editor_select_slot();
        }
        plat_unlock(lock);
        return true;
    }

    int slot_step = plat_enc(EN_PRESET), field_step = plat_enc(EN_SELECT), value_step = plat_enc(EN_K1);
    int index_step = plat_enc(EN_K2), key_step = plat_enc(EN_K3), lane_step = plat_enc(EN_K4);
    if (!pressed && !slot_step && !field_step && !value_step && !index_step && !key_step && !lane_step)
        return true;
    uint32_t lock = plat_lock();
    unsigned phase = fmpm_editor.phase;
    if (phase == VOICE_EDITOR_DESTINATION) {
        if (pressed & home) {
            fmpm_editor_close();
            plat_unlock(lock);
            return true;
        }
        if (fmpm_editor.copy && (slot_step || field_step)) {
            if (field_step % 2) {
                fmpm_editor.dest_bank = fmpm_editor.dest_bank == FMPM_INTERNAL_BANK ? FMPM_CUSTOM_BANK : FMPM_INTERNAL_BANK;
                fmpm_editor.slot = 0;
            }
            unsigned slots = fmpm_editor.dest_bank == FMPM_INTERNAL_BANK ? FMPM_INTERNAL_SLOTS : FMPM_CUSTOM_SLOTS;
            fmpm_editor.slot = (uint8_t)fmpm_menu_step(fmpm_editor.slot, slot_step, slots);
            fmpm_editor.replace_confirmed = fmpm_editor.import_busy = false;
            fmpm_editor.save_result = FMPM_SAVE_READY;
            fmpm_ui.redraw = true;
        }
        if (pressed & (save | enter)) {
            fmpm_editor_select_slot();
            fmpm_ui.redraw = true;
        }
    } else if (phase == VOICE_EDITOR_EXIT) {
        if (field_step) {
            fmpm_editor.discard_selected = fmpm_menu_step(fmpm_editor.discard_selected, field_step, 2);
            fmpm_ui.redraw = true;
        }
        if (pressed & home || (pressed & enter && !fmpm_editor.discard_selected))
            fmpm_editor_set_phase(fmpm_editor.return_phase);
        else if (pressed & enter)
            fmpm_editor_set_phase(VOICE_EDITOR_DISCARDING);
        else if (pressed & save) {
            fmpm_editor.exit_after_save = true;
            fmpm_editor_save_draft();
        }
    } else if (phase == VOICE_EDITOR_MENU || phase == VOICE_EDITOR_FIELDS) {
        if (pressed & home) {
            if (fmpm_editor.changed) {
                fmpm_editor.return_phase = (uint8_t)phase;
                fmpm_editor.discard_selected = false;
                fmpm_editor_set_phase(VOICE_EDITOR_EXIT);
            } else {
                fmpm_editor_close();
            }
        } else if (pressed & save && fmpm_editor.changed) {
            fmpm_editor.return_phase = (uint8_t)phase;
            fmpm_editor_save_draft();
        } else if (shortcut >= 0) {
            if (pressed & menus) {
                bool effects = fmpm_editor.group >= EDIT_REVERB;
                if (effects != (shortcut >= EDIT_REVERB))
                    fmpm_editor.group = (uint8_t)shortcut;
                fmpm_editor_set_phase(VOICE_EDITOR_MENU);
            } else {
                fmpm_editor.group = (uint8_t)shortcut;
                fmpm_editor_open_group();
            }
        } else if (phase == VOICE_EDITOR_MENU) {
            unsigned first = fmpm_editor.group >= EDIT_REVERB ? EDIT_REVERB : EDIT_CONTROL;
            unsigned count = first == EDIT_REVERB ? EDIT_GROUPS - EDIT_REVERB :
                fmpm_editor.dest_bank == FMPM_INTERNAL_BANK ? EDIT_CURVES : EDIT_REVERB;
            fmpm_editor.group = (uint8_t)(first + fmpm_menu_step(fmpm_editor.group - first, field_step, count));
            if (pressed & enter)
                fmpm_editor_open_group();
            fmpm_ui.redraw |= field_step != 0;
        } else if (fmpm_editor.group == EDIT_CURVES) {
            if (field_step) {
                fmpm_editor.curve = (uint8_t)fmpm_menu_step(fmpm_editor.curve, field_step, FMPM_CURVE_GROUPS);
                fmpm_editor.curve_lane = fmpm_editor.curve_point = 0;
            }
            struct fmpm_curve_edit view = {0};
            fmpm_editor_curve(0, 0, &view);
            if (view.lanes) {
                fmpm_editor.curve_point = (uint8_t)fmpm_menu_step(fmpm_editor.curve_point, index_step, view.points + 1);
                fmpm_editor.curve_lane = (uint8_t)fmpm_menu_step(fmpm_editor.curve_lane, lane_step, view.lanes);
                if (fmpm_editor_curve(value_step, key_step, &view))
                    fmpm_editor.changed = fmpm_editor.preview_pending = true;
            }
            fmpm_ui.redraw |= field_step || value_step || index_step || key_step || lane_step;
#if FMPM_FACTORY_REVERB || FMPM_FACTORY_EQ
        } else if (fmpm_editor.group == EDIT_FX_PROFILE) {
            if (value_step) {
                fmpm_editor_select_profile(value_step);
                fmpm_ui.redraw = true;
            }
#endif
        } else {
            if (field_step)
                fmpm_editor.field = (uint16_t)fmpm_editor_field_at(fmpm_editor.group, fmpm_editor.field, field_step);
            unsigned format = fmpm_editor_parameters[fmpm_editor.field].format;
            if (format == EDIT_NAME)
                fmpm_editor.name_position = (uint8_t)fmpm_menu_step(fmpm_editor.name_position, index_step,
                    fmpm_editor_parameters[fmpm_editor.field].address);
            if (format == EDIT_KEY_PITCH || format == EDIT_KEY_SENSITIVITY)
                fmpm_editor.key = (uint8_t)fmpm_menu_step(fmpm_editor.key, index_step, 128);
            if (value_step)
                fmpm_editor_change(value_step);
            fmpm_ui.redraw |= field_step || value_step || index_step;
        }
    }
    plat_unlock(lock);
    return true;
}

static void fmpm_editor_audio(void)
{
    unsigned slot = fmpm_editor.slot;
    unsigned phase = fmpm_editor.phase;
    unsigned dest = fmpm_editor.dest_bank;
    bool internal = dest == FMPM_INTERNAL_BANK;
    struct fmpm_performance *perf = &fmpm_voice.performance;
    bool current = perf->bank == dest && perf->program == slot;
    bool preview = (phase == VOICE_EDITOR_FIELDS || phase == VOICE_EDITOR_MENU) &&
        fmpm_editor.preview_pending && current && fmpm_voice.performance.active_note == NO_NOTE;
    bool validate = phase == VOICE_EDITOR_VALIDATING;
    if (preview || validate) {
        fmpm_editor.preview_pending = false;
        int result = current ? 0 : fmpm_synth_select(&fmpm_voice, dest, slot, NULL);
        if (!result && internal) {
            const uint8_t *base = fmpm_performance_voice_record(perf, fmpm_internal_draft.bank,
                                                               fmpm_internal_draft.program, NULL);
            result = base ? fmpm_synth_preview_parts(&fmpm_voice, fmpm_internal_draft.common,
                base + FMPM_PATCH_COMMON_BYTES, fmpm_internal_draft.controls, &fmpm_editor.overrides) : -1;
        } else if (!result) {
            result = fmpm_synth_preview_voice(&fmpm_voice, fmpm_editor_record(), &fmpm_editor.overrides);
        }
        fmpm_editor.preview_failed = result != 0;
        if (fmpm_editor.preview_failed)
            fmpm_audio.failed |= fmpm_synth_select(&fmpm_voice, dest, slot, NULL) < 0;
        fmpm_editor.previewed = !fmpm_editor.preview_failed;
        fmpm_restart_effects();
        if (validate) {
            fmpm_update_note_owner();
            fmpm_clear_note_owners();
            if (!result)
                fmpm_editor_stage_save();
            else {
                fmpm_editor.exit_after_save = false;
                fmpm_editor_set_phase(fmpm_editor.return_phase);
            }
        } else {
            fmpm_ui.redraw = true;
        }
    } else if (phase == VOICE_EDITOR_LOADING) {
        unsigned bank = fmpm_editor.source_bank, program = fmpm_editor.source_program;
        struct fmpm_internal_voice overlay;
        const struct fmpm_internal_voice *saved = NULL;
        if (bank == FMPM_INTERNAL_BANK) {
            saved = fmpm_performance_internal(perf, program, &overlay);
            bank = saved ? saved->bank : 1;
            if (saved)
                program = saved->program;
        }
        const uint8_t *record = fmpm_performance_voice_record(perf, bank, program, NULL);
        if (!record || !fmpm_valid_custom(record)) {
            fmpm_editor.save_result = FMPM_SAVE_FAILED;
            fmpm_editor_set_phase(VOICE_EDITOR_DESTINATION);
            return;
        }
        if (saved && saved->version == FMPM_INTERNAL_NATIVE_VERSION) {
            fmpm_internal_materialize(&overlay, saved, record, perf->tables);
            saved = &overlay;
        }
        memcpy(fmpm_editor_record(), saved ? saved->common : record, FMPM_PATCH_COMMON_BYTES);
        if (internal) {
            fmpm_internal_draft.bank = (uint8_t)bank;
            fmpm_internal_draft.program = (uint8_t)program;
            fmpm_internal_draft.version = FMPM_INTERNAL_VERSION;
        } else {
            memcpy(fmpm_editor_element(), record + FMPM_PATCH_COMMON_BYTES, FMPM_ELEMENT_BYTES);
        }
        memcpy(fmpm_editor_element(), saved ? saved->controls : record + FMPM_PATCH_COMMON_BYTES,
               FMPM_INTERNAL_CONTROLS);
        if (saved) {
            fmpm_editor.overrides = saved->overrides;
        } else if (bank == FMPM_CUSTOM_BANK && (fmpm_custom_extended & (1u << program))) {
            memcpy(&fmpm_editor.overrides, record + FMPM_PATCH_BYTES, FMPM_LEGACY_OVERRIDE_BYTES);
            fmpm_editor.overrides.model_options = fmpm_custom_model_options & (1u << program)
                ? record[FMPM_CUSTOM_LEGACY_EDIT_BYTES] : 0;
        } else {
            fmpm_voice_overrides_default(&fmpm_editor.overrides, &factory_tables.typed.presets);
        }
        if (fmpm_editor.copy)
            fmpm_editor_stage_save();
        else
            fmpm_editor_enter_draft();
    } else if (phase == VOICE_EDITOR_RECALLING || phase == VOICE_EDITOR_DISCARDING) {
        bool recall = phase == VOICE_EDITOR_RECALLING || (fmpm_editor.previewed && current);
        int result = recall ? fmpm_synth_select(&fmpm_voice, dest, slot, NULL) : 0;
        fmpm_editor.preview_failed = false;
        fmpm_editor.previewed = false;
        if (recall && !result) {
            perf->sources[0] = 33;
            perf->sources[32] = fmpm_midi_bank_lsb(dest);
            fmpm_update_note_owner();
            fmpm_clear_note_owners();
            fmpm_restart_effects();
        }
        fmpm_audio.failed |= result < 0;
        if (phase == VOICE_EDITOR_DISCARDING || fmpm_editor.exit_after_save)
            fmpm_editor_close();
        else if (fmpm_editor.copy) {
            fmpm_editor.copy = false;
            fmpm_editor_enter_draft();
        } else {
            fmpm_editor_set_phase(fmpm_editor.return_phase);
        }
    }
}

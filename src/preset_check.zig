//! Compare the C preset implementation against the recovered desktop reference.
const std = @import("std");
const reference = @import("preset.zig");
const Setup = @import("midi_setup.zig").Setup;
const Notes = @import("note_state.zig").Notes;
const envelopes = @import("envelope.zig");
const amplitude = @import("amplitude.zig");
const transform = @import("controller_transform.zig");
const pitch = @import("pitch.zig");
const Sources = @import("vibrato.zig").Sources;
const vibrato = @import("vibrato.zig");
const pitch_envelope = @import("pitch_envelope.zig");
const voice = @import("voice_coefficients.zig");
const resonator = @import("resonator_filter.zig");
const setup_coefficients = @import("setup_coefficients.zig");
const note_coefficients = @import("note_coefficients.zig");
const waveguide = @import("waveguide_coefficients.zig");
const child = @import("child_reed.zig");
const motion = @import("modulated_coefficients.zig");
const attenuation = @import("control_coefficients.zig").attenuationFromRom;
const c = @cImport({
    @cInclude("performance.h");
    @cInclude("envelope.h");
    @cInclude("control_math.h");
    @cInclude("pitch.h");
    @cInclude("voice_control.h");
    @cInclude("voice_motion.h");
});
const table_data = @embedFile("preset_tables.bin");

pub fn main() !void {
    const allocator = std.heap.page_allocator;
    const args = try std.process.argsAlloc(allocator);
    defer std.process.argsFree(allocator, args);
    if (args.len != 3) return error.ExpectedRomAndBank;
    const rom = try std.fs.cwd().readFileAlloc(allocator, args[1], 0x100000);
    defer allocator.free(rom);
    const bank_data = try std.fs.cwd().readFileAlloc(allocator, args[2], 0x100000);
    defer allocator.free(bank_data);
    const tables = std.mem.bytesToValue(c.struct_fmpm_preset_tables, table_data);
    var preset: c.struct_fmpm_preset = undefined;
    c.fmpm_preset_init(&preset, &tables);
    var oracle = try reference.Preset.init(rom);
    var scratch: [c.FMPM_PATCH_GROUP_BYTES]u8 = undefined;
    var envelope_tables: c.struct_fmpm_envelope_tables = undefined;
    @memcpy(std.mem.asBytes(&envelope_tables.attenuation), rom[0xce08c..0xce88c]);
    @memcpy(std.mem.asBytes(&envelope_tables.attack_floor), rom[0xdf92c..0xdf9ac]);
    @memcpy(std.mem.asBytes(&envelope_tables.release_floor), rom[0xdf9ac..0xdfa2c]);
    var modulation_tables: c.struct_fmpm_modulation_tables = undefined;
    @memcpy(std.mem.asBytes(&modulation_tables.level), rom[0xce98c..0xcea8c]);
    @memcpy(&modulation_tables.shape, rom[0xdfdf0..0xdfe70]);
    const pitch_tables = std.mem.bytesToValue(c.struct_fmpm_pitch_tables, rom[0xdfe70..0xe2f70]);
    var lfo: c.struct_fmpm_lfo_tables = undefined;
    @memcpy(std.mem.asBytes(&lfo.increment), rom[0xcea8c..0xcf536]);
    @memcpy(&lfo.waveform, rom[0xcf536..0xd0536]);
    @memcpy(std.mem.asBytes(&lfo.speed), rom[0xd0536..0xd0636]);
    @memcpy(std.mem.asBytes(&lfo.depth), rom[0xdfa2c..0xdfb2c]);
    @memcpy(&lfo.delay, rom[0xdfb2c..0xdfbac]);
    @memcpy(std.mem.asBytes(&lfo.filter_depth), rom[0xe3070..0xe309e]);
    var voice_tables: c.struct_fmpm_voice_tables = undefined;
    @memcpy(std.mem.asBytes(&voice_tables.attenuation_floor), rom[0xce88c..0xce98c]);
    @memcpy(std.mem.asBytes(&voice_tables.frequency), rom[0xd4d84..0xd4e84]);
    @memcpy(std.mem.asBytes(&voice_tables.noise), rom[0xcd830..0xcd88c]);
    @memcpy(std.mem.asBytes(&voice_tables.log_period), rom[0xcd88c..0xce08c]);
    const voice_sources: c.struct_fmpm_voice_sources = .{
        .presets = &tables,
        .envelopes = &envelope_tables,
        .modulation = &modulation_tables,
        .voice = &voice_tables,
    };
    var curve_count: usize = 0;
    for (0..2) |bank| {
        for (0..128) |program| {
            const record = c.fmpm_patch_read(bank_data.ptr, bank_data.len, @intCast(bank), @intCast(program), &scratch);
            if (record == null or c.fmpm_preset_load(&preset, &tables, record) != 0) return error.CPresetLoad;
            try oracle.load(rom, @intCast(bank), @intCast(program));
            if (!std.mem.eql(u8, &preset.header, &oracle.header) or
                !std.mem.eql(u8, &preset.part, &oracle.part) or
                !std.mem.eql(u8, &preset.extra, &oracle.extra) or
                !std.mem.eql(u8, &preset.effects, &oracle.effects) or
                !std.mem.eql(u8, &preset.element, &oracle.element)) return error.PresetMismatch;
            if (c.fmpm_preset_mode(&preset) != try oracle.algorithmMode()) return error.ModeMismatch;
            try checkEnvelopes(rom, &oracle, &preset, &tables, &envelope_tables);
            try checkGains(rom, &oracle, &preset, &tables, &envelope_tables, &modulation_tables, &pitch_tables);
            // The H8 skips descending and out-of-range rows in these factory
            // curves. Give the strict Zig reader equivalent padded tables.
            var curve_oracle = oracle;
            if (bank == 1 and program == 58) {
                padCurvePoints(curve_oracle.element[0x1f9..0x235], 5); // Andean, group 26
                padCurvePoints(curve_oracle.element[0x237..0x25b], 3); // Andean, group 27
            }
            if (bank == 1 and (program == 117 or program == 118)) {
                padCurvePoints(curve_oracle.element[0x2a3..0x2ab], 2); // Squeeze and MouthKey, group 34
            }
            try checkVoice(rom, &curve_oracle, &preset, &voice_sources, &lfo);
            checkMotion(rom, &curve_oracle, &preset, &voice_sources) catch |err| {
                std.debug.print("Motion check failed on bank {d} program {d} ({s}): {s}.\n", .{ bank, program, oracle.name(), @errorName(err) });
                return err;
            };
            for (0..128) |key| {
                if (c.fmpm_preset_event_key(&preset, @intCast(key)) != oracle.eventKey(@intCast(key))) return error.EventKeyMismatch;
                if (c.fmpm_preset_control_key(&preset, @intCast(key)) != oracle.controlKey(@intCast(key))) return error.ControlKeyMismatch;
            }
            for (0..reference.group_count) |index| {
                const group = try oracle.group(rom, index);
                for (0..reference.lanes(group.kind)) |lane| {
                    for (0..128) |key| {
                        var value: i16 = undefined;
                        const result = c.fmpm_preset_curve(&preset, &tables, @intCast(index), @intCast(key), @intCast(lane), &value);
                        const expected = reference.curveLane(&curve_oracle.element, group, @intCast(key), @intCast(lane));
                        if (expected) |number| {
                            if (result != 0 or value != number) {
                                std.debug.print("Mismatch: bank {d} program {d} group {d} lane {d} key {d}, expected {d}, got {d} ({d})\n", .{ bank, program, index, lane, key, number, value, result });
                                return error.CurveMismatch;
                            }
                        } else |_| {
                            if (result == 0) return error.ExpectedInvalidCurve;
                        }
                        curve_count += 1;
                    }
                }
            }
        }
    }
    std.debug.print("256 preset states and model choices, 32768 key mappings, and {d} curve evaluations match.\n", .{curve_count});
    try checkPerformance(rom, bank_data, &tables, &scratch);
    std.debug.print("Pitch envelopes, vibrato, resonator filter, voice setup and note excitation match across both banks.\n", .{});
    std.debug.print("Pressure, envelopes, six gain coefficient writes and primary pitch delay match across all 256 presets.\n", .{});
}

fn padCurvePoints(points: []u8, stride: usize) void {
    var last: usize = 0;
    var offset = stride;
    while (offset < points.len) : (offset += stride) {
        const key = points[offset];
        if (key < points[last] or key >= 128) {
            @memcpy(points[offset..][0..stride], points[last..][0..stride]);
        } else {
            last = offset;
        }
    }
}

fn checkEnvelopes(rom: []const u8, oracle: *const reference.Preset, preset: *const c.struct_fmpm_preset, tables: *const c.struct_fmpm_preset_tables, envelope_tables: *const c.struct_fmpm_envelope_tables) !void {
    for ([_]u7{ 12, 60, 106 }) |midi_key| {
        for ([_]u7{ 1, 61, 127 }) |velocity| {
            for ([_]bool{ false, true }) |pressure| {
                const key = if (pressure) oracle.controlKey(midi_key) else oracle.eventKey(midi_key);
                const expected = if (pressure)
                    try envelopes.pressureConfigurationForVelocity(oracle, rom, key, velocity)
                else
                    try envelopes.amplitudeConfiguration(oracle, rom, key, velocity);
                var config: c.struct_fmpm_envelope_config = undefined;
                if (c.fmpm_envelope_configure(preset, tables, envelope_tables, key, velocity, pressure, &config) != 0 or
                    !std.mem.eql(i16, &expected.rates, &config.rates) or
                    !std.mem.eql(i32, &expected.targets, &config.targets) or
                    !std.mem.eql(i32, &expected.thresholds, &config.thresholds)) return error.EnvelopeConfigurationMismatch;
                var native: c.struct_fmpm_envelope = .{ .stage = 0, .level = 0 };
                var trace: envelopes.Envelope = .{ .stage = 0 };
                const mode: u8 = if (pressure) preset.element[0x35c] else 1;
                for (0..128) |tick| {
                    if (tick == 64) {
                        native.stage = 3;
                        trace.release();
                    }
                    if (c.fmpm_envelope_step(&native, &config, mode) != trace.step(&expected, mode) or
                        native.stage != trace.stage or native.level != trace.level) return error.EnvelopeStepMismatch;
                }
            }
        }
    }
}

fn checkPerformance(rom: []const u8, bank_data: []const u8, tables: *const c.struct_fmpm_preset_tables, scratch: *[c.FMPM_PATCH_GROUP_BYTES]u8) !void {
    var actual: c.struct_fmpm_performance = undefined;
    if (c.fmpm_performance_init(&actual, tables, bank_data.ptr, bank_data.len, scratch) != 0) return error.InitPerformance;
    var oracle = try Setup.init(rom);
    var notes: Notes = .{};
    var parser: c.struct_fmpm_midi_parser = std.mem.zeroes(c.struct_fmpm_midi_parser);
    const gesture = [_]u8{
        0xb0, 2,  23,   65, 127,  0x90, 67,   0xfe, 90,  60,   64,   62, 68, 0xe0, 17, 81,
        0xd0, 33, 0xb0, 11, 92,   2,    108,  0x90, 62,  0,    0x80, 60, 20, 67,   20, 0xb0,
        2,    0,  121,  0,  0xf6, 61,   0x91, 64,   100, 0xa0, 62,   22,
    };
    // The older desktop oracle always falls back to a held note. Verify the
    // shared single-note controls on the Poly-flagged voices. The panel
    // regression covers their ROM-derived release behavior separately.
    const single_note = [_]u8{
        0xb0, 2, 23, 65, 127, 0x90, 62, 0xfe, 68, 0xe0, 17, 81,
        0xd0, 33, 0xb0, 11, 92, 2, 108, 0x90, 62, 0, 0xb0, 2, 0, 121, 0,
    };
    for (0..2) |bank| {
        for (0..128) |program| {
            const selection = [_]u8{ 0xb0, 0, 33, 32, @intCast(bank), 0xc0, @intCast(program) };
            try comparePerformance(rom, &oracle, &notes, &actual, &parser, scratch, &selection);
            const messages: []const u8 = if (actual.preset.part[5] == 1) &single_note else &gesture;
            try comparePerformance(rom, &oracle, &notes, &actual, &parser, scratch, messages);
        }
    }
    // These panel and transport behaviors are outside the reference receiver.
    if (c.fmpm_performance_message(&actual, 0xb0, 32, 9, scratch).type != c.FMPM_CONTROL or
        c.fmpm_performance_message(&actual, 0xc0, 11, 0, scratch).type != c.FMPM_INVALID_PATCH or
        actual.bank != 1 or actual.program != 127) return error.InvalidPatchChangedSelection;
    var other_port: c.struct_fmpm_midi_parser = std.mem.zeroes(c.struct_fmpm_midi_parser);
    _ = c.fmpm_performance_byte(&actual, &parser, 0x90, scratch);
    _ = c.fmpm_performance_byte(&actual, &parser, 60, scratch);
    _ = c.fmpm_performance_byte(&actual, &other_port, 0xb0, scratch);
    _ = c.fmpm_performance_byte(&actual, &other_port, 2, scratch);
    if (c.fmpm_performance_byte(&actual, &parser, 100, scratch).type != c.FMPM_NOTE or
        c.fmpm_performance_byte(&actual, &other_port, 70, scratch).type != c.FMPM_CONTROL or
        c.fmpm_performance_message(&actual, 0xb0, 123, 0, scratch).type != c.FMPM_RELEASE or
        c.fmpm_performance_message(&actual, 0xb0, 120, 0, scratch).type != c.FMPM_SILENCE)
        return error.MidiPortOrRelease;
    std.debug.print("Wind MIDI gesture matches across all 256 presets. Invalid banks and independent port parsers verified.\n", .{});
}

fn comparePerformance(rom: []const u8, oracle: *Setup, notes: *Notes, actual: *c.struct_fmpm_performance, parser: *c.struct_fmpm_midi_parser, scratch: *[c.FMPM_PATCH_GROUP_BYTES]u8, bytes: []const u8) !void {
    for (bytes) |byte| {
        const outcome = c.fmpm_performance_byte(actual, parser, byte, scratch);
        var expected: c.fmpm_event_type = c.FMPM_NONE;
        if (oracle.feed(rom, byte) catch null) |event| {
            if (event == .control) switch (event.control) {
                .controller, .pitch => expected = c.FMPM_CONTROL,
                .program => expected = c.FMPM_PATCH,
                .reset_controllers => expected = c.FMPM_RESET_CONTROLS,
                .note => |message| {
                    if (notes.apply(&oracle.preset, message)) |note| {
                        expected = if (note.on) c.FMPM_NOTE else c.FMPM_RELEASE;
                        // The desktop note scheduler exposes the raw MIDI velocity.
                        const depth: i32 = oracle.preset.part[0x0c];
                        const offset: i32 = oracle.preset.part[0x0d];
                        const velocity = std.math.clamp(@divTrunc(depth * @as(i32, note.velocity), 64) + 2 * (offset - 64), 1, 127);
                        if (note.on and (outcome.midi_key != note.midi_key or
                            outcome.model_key != note.key or
                            outcome.event_key != oracle.preset.eventKey(note.midi_key) or
                            outcome.velocity != velocity or actual.sources[97] != velocity or outcome.retrigger != note.retrigger))
                            return error.MidiArticulationMismatch;
                    }
                },
                else => {},
            };
        }
        const controls = &oracle.receiver.controls.controllers;
        if (outcome.type != expected or
            !std.mem.eql(u8, actual.sources[0..97], controls[0..97]) or
            !std.mem.eql(u8, actual.sources[98..], controls[98..]) or
            !std.mem.eql(u8, &actual.preset.part, &oracle.preset.part))
        {
            std.debug.print("MIDI mismatch at bank {d}, program {d}, byte {x}, event {d} vs {d}\n", .{ actual.bank, actual.program, byte, outcome.type, expected });
            return error.MidiStateMismatch;
        }
    }
}

fn checkGains(rom: []const u8, oracle: *const reference.Preset, preset: *const c.struct_fmpm_preset, tables: *const c.struct_fmpm_preset_tables, envelope_tables: *const c.struct_fmpm_envelope_tables, modulation_tables: *const c.struct_fmpm_modulation_tables, pitch_tables: *const c.struct_fmpm_pitch_tables) !void {
    const mode = try oracle.algorithmMode();
    const slots = if (mode == 0) [6]u8{ 0x1d, 0xe5, 0xe7, 0x07, 0xa8, 0xf3 } else [6]u8{ 0x1d, 0xd9, 0xdb, 0x07, 0xa7, 0xe5 };
    for ([_]u7{ 36, 63, 89 }) |midi_key| {
        const key = oracle.controlKey(midi_key);
        const event_key = oracle.eventKey(midi_key);
        for ([_]u7{ 0, 1, 2, 40, 75, 127 }) |breath| {
            var sources: [128]u8 = @splat(breath);
            sources[98] = if (breath < 64) 32 else 96;
            sources[99] = 32;
            const mode_setting = oracle.element[0x35c];
            const configuration = try envelopes.pressureConfiguration(oracle, rom, key);
            var native_env: c.struct_fmpm_envelope = .{ .stage = 0, .level = 0 };
            var expected_env: envelopes.Envelope = .{ .stage = 0 };
            var c_config: c.struct_fmpm_envelope_config = undefined;
            if (c.fmpm_envelope_configure(preset, tables, envelope_tables, key, 127, true, &c_config) != 0) return error.CPressureConfig;
            const assigned = transform.assigned(rom, &oracle.element, &sources, 0x0b, .pressure, false);
            const value = transform.modified(&oracle.extra, &sources, 3, .pressure, assigned);
            const expression = if (mode_setting == 0) value else (@as(i32, expected_env.step(&configuration, mode_setting)) * (value + 1)) >> 7;
            const pressure: u7 = @intCast((expression * 114) >> 7);
            if (c.fmpm_pressure_level(preset, modulation_tables, &sources, &native_env, &c_config, 113) != pressure) return error.PressureModulationMismatch;
            const amplitude_gain = amplitude.envelopeGain(breath, @intCast(oracle.element[0x3c2]));
            if (c.fmpm_amplitude_envelope_gain(breath, oracle.element[0x3c2]) != amplitude_gain) return error.AmplitudeGainMismatch;
            const low = try reference.curve(&oracle.element, try oracle.group(rom, 44), key);
            const high = try reference.curve(&oracle.element, try oracle.group(rom, 43), key);
            const low_exponent: u16 = @intCast(64 * (127 - std.math.clamp(low + @as(i16, oracle.part[0x6b]) - 64, 0, 127)));
            const high_exponent: u16 = @intCast(68 * (127 - std.math.clamp(high - @as(i16, oracle.part[0x6a]) + 64, 0, 127)) + 384);
            const expected = [_]u16{
                @as(u16, pressure) * 258,
                attenuation(rom, low_exponent),
                attenuation(rom, high_exponent),
                try amplitude.level(oracle, rom, &sources, event_key, amplitude_gain, true),
                try amplitude.driver(oracle, rom, key, &sources, pressure),
                amplitude.output(oracle, rom, &sources, .{ .master = 113, .expression_receive = true }),
            };
            var writes: [c.FMPM_GAIN_WRITES]c.struct_fmpm_coefficient_write = undefined;
            if (c.fmpm_gain_coefficients(preset, tables, envelope_tables, modulation_tables, &sources, .{
                .key = key,
                .event_key = event_key,
                .amplitude_gain = amplitude_gain,
                .pressure = pressure,
                .master_volume = 113,
                .expression_receive = true,
                .part = 0,
            }, &writes) != 0) return error.CGainCoefficients;
            for (writes, expected, slots) |actual, word, slot| {
                if (actual.slot != slot or actual.word != word) return error.GainCoefficientMismatch;
            }
            const detune: i16 = @as(i16, breath) - 64;
            const actual_base = c.fmpm_pitch_base(preset, envelope_tables, key, detune);
            const expected_base = pitch.Base.init(oracle, rom, key, detune);
            if (actual_base.period != expected_base.period or actual_base.fine != expected_base.fine) return error.PitchBaseMismatch;
            const embouchure = Sources.read(oracle, &sources).embouchure(&oracle.part);
            if (c.fmpm_pitch_embouchure(preset, &sources) != embouchure) return error.PitchBendMismatch;
            const expected_delay = try pitch.primary(oracle, rom, key, expected_base, embouchure, pressure, -40, 21);
            var actual_delay: c.struct_fmpm_pitch_delay = undefined;
            if (c.fmpm_primary_delay(preset, tables, envelope_tables, pitch_tables, key, actual_base, embouchure, pressure, -40, 21, &actual_delay) != 0 or
                actual_delay.argument != expected_delay.argument or actual_delay.embouchure != expected_delay.embouchure or
                actual_delay.compensation != expected_delay.compensation or actual_delay.fraction != expected_delay.words.fraction or
                actual_delay.coarse != expected_delay.words.coarse) return error.PrimaryDelayMismatch;
        }
    }
}

fn checkVoice(rom: []const u8, oracle: *const reference.Preset, preset: *const c.struct_fmpm_preset, tables: *const c.struct_fmpm_voice_sources, lfo_tables: *const c.struct_fmpm_lfo_tables) !void {
    var c_setup: [c.FMPM_SETUP_WRITES]c.struct_fmpm_coefficient_write = undefined;
    var setup: setup_coefficients.Bank = .{};
    var setup_buffer: setup_coefficients.Buffer = undefined;
    const expected_setup = try setup.update(oracle, rom, &setup_buffer);
    try equalWrites(c.fmpm_setup_writes(preset, tables, &c_setup), &c_setup, expected_setup);

    var c_bank = std.mem.zeroes(c.struct_fmpm_voice_bank);
    var bank: voice.Bank = .{};
    var buffer: voice.Buffer = undefined;
    var writes: [c.FMPM_VOICE_WRITES]c.struct_fmpm_coefficient_write = undefined;
    for ([_]u7{ 36, 65, 89 }) |midi_key| {
        const key = oracle.controlKey(midi_key);
        const event_key = oracle.eventKey(midi_key);
        const vel: u7 = midi_key;
        var c_pitch: c.struct_fmpm_pitch_envelope = undefined;
        var c_vib: c.struct_fmpm_vibrato = undefined;
        var envelope = try pitch_envelope.Envelope.init(oracle, rom, key, vel);
        var osc = try vibrato.Vibrato.init(oracle, rom, key);
        if (c.fmpm_pitch_envelope_init(&c_pitch, preset, tables.presets, tables.envelopes, key, vel) != 0 or
            c.fmpm_vibrato_init(&c_vib, preset, tables.presets, tables.envelopes, lfo_tables, key) != 0)
            return error.CModulationInit;
        var context: c.struct_fmpm_voice_context = .{
            .key = key,
            .event_key = event_key,
            .pressure = 0,
            .driver_gain = 0,
            .embouchure = -270,
            .envelope_pitch = 0,
            .vibrato_pitch = 0,
        };
        var sources: [128]u8 = @splat(0);
        sources[98] = 64;
        const expected_note = try bank.note(oracle, rom, key, event_key, context.embouchure, &buffer);
        try equalWrites(c.fmpm_voice_writes(&c_bank, preset, tables, &sources, context, true, false, &writes), &writes, expected_note);

        var excitation: [4]c.struct_fmpm_coefficient_write = undefined;
        const expected_excitation = try note_coefficients.excitation(oracle, rom, key, vel, -270, 41);
        if (c.fmpm_excitation_writes(preset, tables, key, vel, -270, 41, &excitation) != 4) return error.CExcitation;
        const excitation_slots = if (try oracle.algorithmMode() == 0) [_]u8{ 0x58, 0xa7, 0x40, 0x31 } else [_]u8{ 0x5b, 0xa6, 0x3d, 0x2f };
        for (excitation, expected_excitation, excitation_slots) |actual, word, slot| {
            if (actual.slot != slot or actual.word != word) return error.ExcitationMismatch;
        }

        for (0..192) |tick| {
            sources[1] = @intCast(tick & 127);
            sources[2] = @intCast((tick * 3) & 127);
            sources[96] = @intCast((tick + 9) & 127);
            sources[98] = @intCast((tick + 30) & 127);
            if (tick == 128) {
                osc.release();
                envelope.release();
                c.fmpm_vibrato_release(&c_vib);
                c.fmpm_pitch_envelope_release(&c_pitch);
            }
            const vib = try osc.step(oracle, rom, key, Sources.read(oracle, &sources));
            const pitch_value = envelope.step(oracle);
            const native_pitch = c.fmpm_pitch_envelope_step(&c_pitch, preset);
            var native_vib: c.struct_fmpm_vibrato_output = undefined;
            if (c.fmpm_vibrato_step(&c_vib, preset, tables.presets, lfo_tables, key, c.fmpm_read_sources(preset, &sources), &native_vib) != 0 or
                native_pitch.pitch != pitch_value.pitch or native_pitch.embouchure != pitch_value.embouchure or
                native_vib.pitch != vib.pitch or native_vib.embouchure != vib.embouchure or native_vib.pressure != vib.pressure or
                native_vib.waveform != vib.waveform or native_vib.amount != vib.amount or
                c_vib.level != osc.level or c_vib.stage != osc.stage or c_vib.phase != osc.phase or
                c_pitch.level != envelope.level or c_pitch.stage != envelope.stage)
                return error.ModulationMismatch;

            const level: i32 = @as(i32, @intCast(tick)) * 3821381;
            const offset = resonator.envelope(oracle, level);
            var cutoff: u16 = 0;
            if (c.fmpm_resonator_envelope(preset, level) != offset or
                c.fmpm_resonator_cutoff(preset, tables.presets, tables.envelopes, lfo_tables, tables.modulation, key, 41, &sources, vib.waveform, offset, false, &cutoff) != 0 or
                cutoff != try resonator.cutoff(oracle, rom, key, 41, &sources, vib.waveform, offset)) return error.FilterMismatch;

            if (tick % 24 == 0) {
                context.pressure = sources[2];
                context.driver_gain = 1800 + @as(u16, sources[1]) * 17;
                context.vibrato_pitch = vib.pitch;
                context.envelope_pitch = pitch_value.pitch;
                context.embouchure = vib.embouchure + pitch_value.embouchure;
                const expected = try bank.update(oracle, rom, key, event_key, .{
                    .driver_gain = context.driver_gain,
                    .embouchure = context.embouchure,
                    .pressure = @intCast(context.pressure),
                    .vibrato_pitch = vib.pitch,
                    .envelope_pitch = pitch_value.pitch,
                }, &sources, &buffer);
                try equalWrites(c.fmpm_voice_writes(&c_bank, preset, tables, &sources, context, false, true, &writes), &writes, expected);
            }
        }
    }
}

fn equalWrites(count: c_int, output: []const c.struct_fmpm_coefficient_write, expected: []const @import("pressure_task.zig").Write) !void {
    if (count < 0 or count != expected.len) {
        std.debug.print("Writer returned {d} writes, expected {d}.\n", .{ count, expected.len });
        return error.VoiceWriteCount;
    }
    for (output[0..expected.len], expected) |actual, reference_write| {
        if (actual.slot != reference_write.slot or actual.word != reference_write.word) {
            std.debug.print("Voice write {x}={x} differs from {x}={x}.\n", .{ actual.slot, actual.word, reference_write.slot, reference_write.word });
            return error.VoiceWriteMismatch;
        }
    }
}

fn checkMotion(rom: []const u8, oracle: *const reference.Preset, preset: *const c.struct_fmpm_preset, tables: *const c.struct_fmpm_voice_sources) !void {
    const motion_tables = std.mem.bytesToValue(c.struct_fmpm_motion_tables, rom[0xe2f70..0xe3070]);
    var native_wave = std.mem.zeroes(c.struct_fmpm_waveguide_bank);
    var zig_wave: waveguide.Bank = .{};
    var native_child = std.mem.zeroes(c.struct_fmpm_child_reed);
    var zig_child: child.State = .{};
    var native_motion = std.mem.zeroes(c.struct_fmpm_motion_bank);
    var zig_motion: motion.Bank = .{};
    const mode = try oracle.algorithmMode();
    const slot: u8 = if (mode == 0) 0x7f else 0x82;
    for ([_]u7{ 24, 60, 88 }, 0..) |midi_key, note| {
        const key = oracle.controlKey(midi_key);
        const event_key = oracle.eventKey(midi_key);
        const detune: i16 = @as(i16, midi_key) - 60;
        const base = pitch.Base.init(oracle, rom, key, detune);
        const native_base = c.fmpm_pitch_base(preset, tables.envelopes, key, detune);
        var wave_buffer: waveguide.Buffer = undefined;
        var wave_writes: [4]c.struct_fmpm_coefficient_write = undefined;
        const lane: u1 = @intCast(note & 1);
        const expected_wave = zig_wave.note(oracle, rom, key, event_key, base, lane, &wave_buffer) catch return error.ReferenceWaveguide;
        try equalWrites(c.fmpm_waveguide_writes(&native_wave, preset, tables, key, event_key, native_base, lane, &wave_writes), &wave_writes, expected_wave);
        const cached_wave = try zig_wave.note(oracle, rom, key, event_key, base, lane, &wave_buffer);
        try equalWrites(c.fmpm_waveguide_writes(&native_wave, preset, tables, key, event_key, native_base, lane, &wave_writes), &wave_writes, cached_wave);

        zig_motion.throat_period = try motion.throatPeriod(oracle, rom, key, base);
        native_motion.throat_period = c.fmpm_throat_period(preset, tables, key, native_base);
        if (zig_motion.throat_period != native_motion.throat_period) return error.ThroatPeriodMismatch;
        zig_motion.invalidate();
        native_motion.valid = 0;

        for (0..48) |tick| {
            const position: i16 = @as(i16, @intCast(tick)) - 32;
            const embouchure: i16 = @as(i16, @intCast(tick)) * 29 - 624;
            const time: u7 = if (tick < 4 or tick > 39) 0 else 90;
            zig_child.configure(rom, time, @intCast(oracle.element[0x18b]));
            var child_expected: [2]@import("pressure_task.zig").Write = undefined;
            var count: usize = 0;
            if (zig_child.update(oracle, rom, key, base.fine, position, embouchure) catch return error.ReferenceChild) |word| {
                child_expected[0] = .{ .slot = slot, .word = word };
                count = 1;
            }
            child_expected[count] = .{ .slot = slot, .word = zig_child.step() };
            var child_writes: [2]c.struct_fmpm_coefficient_write = undefined;
            try equalWrites(c.fmpm_child_writes(&native_child, preset, tables, key, base.fine, position, embouchure, time, &child_writes), &child_writes, child_expected[0 .. count + 1]);
            if (native_child.reciprocal != zig_child.reciprocal or native_child.committed != zig_child.committed)
                return error.ChildStateMismatch;

            const pressure: u7 = @intCast(tick * 2);
            const sources: [128]u8 = @splat(pressure);
            var motion_buffer: motion.Buffer = undefined;
            var motion_writes: [7]c.struct_fmpm_coefficient_write = undefined;
            const expected_motion = zig_motion.update(oracle, rom, key, &sources, pressure, tick < 32, tick == 0, &motion_buffer) catch return error.ReferenceMotion;
            try equalWrites(c.fmpm_motion_writes(&native_motion, preset, tables, &motion_tables, &sources, key, pressure, tick < 32, tick == 0, &motion_writes), &motion_writes, expected_motion);
        }
    }
}

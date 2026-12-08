//! Check C coefficient delivery and EQ generation against the desktop reference.
const std = @import("std");
const bridge = @import("coefficient_bridge.zig");
const Bank = @import("coefficient_setup.zig").Bank;
const biquad = @import("biquad_coefficients.zig");
const eq_bank = @import("eq_bank.zig");
const Voice = @import("voice.zig").Voice;

pub const c = @cImport(@cInclude("coefficients.h"));
const initial = @embedFile("synthesis_data.bin");
const post = @embedFile("post_data.bin");

pub fn check(rom: []const u8, reference: *Voice, native: *c.struct_fmpm_dsp) !void {
    var tables: c.struct_fmpm_coefficient_tables = undefined;
    for ([_]usize{ 0xd4f12, 0xd5d1a, 0xd6b22 }, &tables.image) |base, *destination| {
        @memcpy(std.mem.asBytes(destination), rom[base + 1024 ..][0..512]);
    }
    @memcpy(std.mem.asBytes(&tables.eq_pole), rom[0xd11a6..0xd13a6]);
    @memcpy(std.mem.asBytes(&tables.eq_gain), rom[0xd13a6..0xd14a6]);
    @memcpy(&tables.eq_reciprocal, rom[0xd14a6..0xd4ca6]);

    var delivery_cases: usize = 0;
    for (0..3) |mode| {
        reference.* = try Voice.init(@intCast(mode), 53, .down);
        if (c.fmpm_dsp_reset(native, @intCast(mode), initial, post) != 0) return error.NativeReset;
        var fresh = try Bank.init(@intCast(mode));
        try bridge.initialize(reference, rom, &fresh);
        if (c.fmpm_coefficients_init(native, &tables, true) != 0 or
            !std.mem.eql(u8, &native.memory, &reference.memory)) return error.ImageMismatch;
        var same = try Bank.reselect(@intCast(mode));
        try bridge.initialize(reference, rom, &same);
        if (c.fmpm_coefficients_init(native, &tables, false) != 0 or
            !std.mem.eql(u8, &native.memory, &reference.memory)) return error.ReselectMismatch;

        for (0..256) |slot| {
            const expected = bridge.parameter(@intCast(mode), @intCast(slot));
            if (c.fmpm_coefficient_parameter(@intCast(mode), @intCast(slot)) != (if (expected) |index| @as(c_int, index) else -1))
                return error.SlotMismatch;
            const index: u32 = expected orelse continue;
            for ([_]u8{ 0xff, 0 }) |flag| for (0..2) |gate| for ([_]u16{ 0, 1, 0x4000, 0x7fff, 0x8000, 0xffff }) |word| {
                const flags_address = 0xc0093ec0 + index;
                storeBoth(reference, native, flags_address, flag, 1);
                storeBoth(reference, native, 0xc00937c0 + 4 * index, 0x3e800000, 4);
                storeBoth(reference, native, 0xc0093a58 + 4 * index, 0xbe000000, 4);
                storeBoth(reference, native, 0xc0093e00, 123, 4);
                storeBoth(reference, native, 0xc0093e04, @intCast(gate), 4);
                storeBoth(reference, native, 0xc0093e0c, 7, 4);
                storeBoth(reference, native, 0xc0093e10, 8, 4);
                if (index >= 0x9b and index <= 0xa2)
                    storeBoth(reference, native, 0xc0093aec + 4 * index, 9, 4);

                try bridge.deliver(reference, &.{.{ .slot = @intCast(slot), .word = word }});
                const write: c.struct_fmpm_coefficient_write = .{ .slot = @intCast(slot), .word = word };
                if (c.fmpm_coefficients_deliver(native, &write, 1) != 0 or
                    !std.mem.eql(u8, &native.memory, &reference.memory)) return error.DeliveryMismatch;
                delivery_cases += 1;
            };
        }
        const invalid_batch = [_]c.struct_fmpm_coefficient_write{ .{ .slot = 7, .word = 0 }, .{ .slot = 255, .word = 0 } };
        if (c.fmpm_coefficients_deliver(native, &invalid_batch, invalid_batch.len) == 0 or
            !std.mem.eql(u8, &native.memory, &reference.memory)) return error.InvalidBatchMutatedState;
    }

    var envelope_tables: c.struct_fmpm_envelope_tables = undefined;
    @memcpy(std.mem.asBytes(&envelope_tables.attenuation), rom[0xce08c..0xce88c]);
    @memcpy(std.mem.asBytes(&envelope_tables.attack_floor), rom[0xdf92c..0xdf9ac]);
    @memcpy(std.mem.asBytes(&envelope_tables.release_floor), rom[0xdf9ac..0xdfa2c]);
    for (0..128) |frequency| {
        for (0..128) |resonance| {
            for (0..128) |gain| {
                var actual: [5]u32 = undefined;
                c.fmpm_eq_generate(&tables, &envelope_tables, .{
                    .frequency = @intCast(frequency),
                    .resonance = @intCast(resonance),
                    .gain = @intCast(gain),
                }, &actual);
                const expected = biquad.generate(rom, @intCast(frequency), @intCast(resonance), @intCast(gain));
                if (!std.mem.eql(u32, &actual, &expected)) return error.BiquadMismatch;
            }
        }
    }
    const NumericValue = @import("numeric.zig").Value;
    for (0..5) |band| {
        const coefficients = biquad.generate(rom, @intCast(23 * band), 64, @intCast(15 * band + 39));
        var packed_words: [10]u16 = undefined;
        const expected = eq_bank.pack(coefficients, band, &packed_words);
        for (0..2) |mode| {
            var writes: [10]c.struct_fmpm_coefficient_write = undefined;
            if (c.fmpm_eq_writes(@intCast(mode), @intCast(band), &coefficients, &writes) != expected.len)
                return error.EqPackCount;
            const start = eq_bank.start(@intCast(mode), band);
            for (writes[0..expected.len], expected, 0..) |write, word, i| {
                if (write.slot != start + i or write.word != word) return error.EqPackMismatch;
            }
        }
        if (c.fmpm_dsp_write_eq(native, @intCast(band), &coefficients) != 0) return error.WriteEq;
        for (coefficients, 0..) |raw, index| {
            var value = NumericValue.fromInt(@as(i32, @bitCast(raw)));
            if (index == 1 or index == 4) value = value.negate();
            const scale = reference.arithmetic.fromBits(if (index == 4) 0x2e800000 else 0x30000000, 4);
            reference.fstore(@intCast(0xc0093cf0 + 20 * band + 4 * index), reference.arithmetic.multiply(value, scale), 4);
        }
        if (!std.mem.eql(u8, &native.memory, &reference.memory)) return error.EqStateMismatch;
    }
    std.debug.print("Three coefficient banks and {d} delivery cases match. All 2,097,152 EQ combinations and five software sections match.\n", .{delivery_cases});
}

fn storeBoth(reference: *Voice, native: *c.struct_fmpm_dsp, address: u32, value: u32, size: u32) void {
    reference.store(address, value, size);
    const offset = address - 0xc0000000 - c.FMPM_DSP_START;
    for (0..size) |index| native.memory[offset + index] = @truncate(value >> @as(u5, @intCast(index * 8)));
}

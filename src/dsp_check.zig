//! Evaluate independent C and Zig audio state under the same live MIDI updates.
const std = @import("std");
const Engine = @import("engine.zig").Engine;
const routing = @import("routing.zig");
const coefficient_check = @import("coefficient_check.zig");
const c = coefficient_check.c;
const initial = @embedFile("synthesis_data.bin");
const post = @embedFile("post_data.bin");

pub fn main() !void {
    const allocator = std.heap.page_allocator;
    const args = try std.process.argsAlloc(allocator);
    defer std.process.argsFree(allocator, args);
    if (args.len != 2) return error.ExpectedRomPath;
    const rom = try std.fs.cwd().readFileAlloc(allocator, args[1], 0x100000);
    defer allocator.free(rom);
    const reference = try allocator.create(Engine);
    defer allocator.destroy(reference);
    const native = try allocator.create(c.struct_fmpm_dsp);
    defer allocator.destroy(native);
    const combined = try allocator.create(c.struct_fmpm_dsp);
    defer allocator.destroy(combined);
    const comparison = try allocator.create(@TypeOf(native.memory));
    defer allocator.destroy(comparison);

    try coefficient_check.check(rom, &reference.voice, native);
    var timer = try std.time.Timer.start();
    var native_ns: u64 = 0;
    for (0..3) |mode| {
        try reference.init(rom);
        reference.voice.mode = @intCast(mode);
        reference.voice.reset();
        if (c.fmpm_dsp_reset(native, @intCast(mode), initial, post) != 0) return error.NativeReset;
        if (!std.mem.eql(u8, &native.memory, &reference.voice.memory)) return error.ResetMismatch;
        // Real factory setups exercise String and Pipe. The recovered retained-period
        // kernel shares the Pipe setup for this diagnostic; factory selection uses 0/1.
        if (mode == 0) {
            try reference.select(0, 63);
        } else {
            try reference.init(rom);
            try reference.select(0, 0);
        }
        try reference.feed(&.{ 0xb0, 2, 58, 0x90, 60, 95 });
        reference.voice.mode = @intCast(mode);
        if (mode == 2) {
            // Exercise the retained-period kernel with a fixed Pipe control
            // snapshot. The live VL70-m bridge configures modes 0 and 1.
            reference.voice.store(0xc009cdd8, @as(u32, @bitCast(@as(f32, 0.125))), 4);
        }
        native.mode = @intCast(mode);
        native.memory = reference.voice.memory;
        combined.* = native.*;

        var peak: f32 = 0;
        for (0..8192) |frame| {
            if (mode < 2 and (reference.control_phase >= @import("engine.zig").sample_rate or frame == 2048 or frame == 4096)) {
                comparison.* = reference.voice.memory;
                if (frame == 2048) try reference.feed(&.{ 0xb0, 2, 110, 0xe0, 0, 72 });
                if (frame == 4096) try reference.feed(&.{ 0x80, 60, 0 });
                try reference.prepareFrame();
                for (&native.memory, &combined.memory, comparison, &reference.voice.memory) |*dest, *joined, before, after| {
                    if (before != after) {
                        dest.* = after;
                        joined.* = after;
                    }
                }
            }
            // Exercise every pair of postprocessor inputs after the live phrase.
            if (frame >= 5888 and (frame - 5888) % 64 == 0) {
                const pair = (frame - 5888) / 64;
                reference.route = .{ .selected = @enumFromInt(pair / 6 + 1), .modulation = @enumFromInt(pair % 6 + 1) };
                reference.route.apply(&reference.voice);
                if (c.fmpm_dsp_route(native, @intCast(pair / 6), @intCast(pair % 6)) != 0) return error.CRoute;
                if (c.fmpm_dsp_route(combined, @intCast(pair / 6), @intCast(pair % 6)) != 0) return error.CRoute;
            }
            if (frame == 4097) {
                try routing.Routing.resetSelector(&reference.voice, 2, true);
                if (c.fmpm_dsp_reset_selector(native, 2, true) != 0) return error.CResetSelector;
                if (c.fmpm_dsp_reset_selector(combined, 2, true) != 0) return error.CResetSelector;
            }

            const cursor = reference.cursor;
            const tone = (try reference.voice.sample(cursor)).toFloat();
            var actual_tone: f32 = undefined;
            const start = timer.read();
            const sample_status = c.fmpm_dsp_sample(native, cursor, &actual_tone);
            native_ns += timer.read() - start;
            if (sample_status != 0 or !equalSample(tone, actual_tone))
                return mismatch(mode, frame, "tone", tone, actual_tone, reference, native);
            reference.voice.store(0xc0093db8, @as(u32, @bitCast(tone)), 4);
            const selected = reference.route.selected.sample(&reference.voice, tone);
            const modulation = reference.route.modulation.sample(&reference.voice, tone);
            const expected = (try reference.voice.monoPost(cursor, selected, modulation)).toFloat();

            var actual: f32 = undefined;
            const post_start = timer.read();
            const post_status = c.fmpm_dsp_post(native, cursor, actual_tone, &actual);
            native_ns += timer.read() - post_start;
            if (post_status != 0 or !equalSample(expected, actual) or
                !std.mem.eql(u8, &reference.voice.memory, &native.memory))
                return mismatch(mode, frame, "post", expected, actual, reference, native);
            var frame_output: f32 = undefined;
            if (c.fmpm_dsp_render_frame(combined, cursor, &frame_output) != 0) return error.CCombinedRender;
            if (!equalSample(expected, frame_output) or !std.mem.eql(u8, &reference.voice.memory, &combined.memory))
                return mismatch(mode, frame, "combined", expected, frame_output, reference, combined);
            peak = @max(peak, @abs(actual));
            reference.advanceClock();
        }
        std.debug.print("Mode {d}: 8192 separate and combined render samples and all state bytes match. Dry peak {d:.4}.\n", .{ mode, peak });
    }
    std.debug.print("C state: {d} bytes. C desktop render time across modes: {d:.1} ms.\n", .{ @sizeOf(c.struct_fmpm_dsp), @as(f64, @floatFromInt(native_ns)) / 1_000_000 });
}

fn equalSample(a: f32, b: f32) bool {
    return @as(u32, @bitCast(a)) == @as(u32, @bitCast(b));
}

fn mismatch(mode: usize, frame: usize, stage: []const u8, expected: f32, actual: f32, reference: *const Engine, native: *const c.struct_fmpm_dsp) error{DspMismatch} {
    std.debug.print("Mode {d}, frame {d}, {s}: expected {x}, got {x}, C fault {}.\n", .{ mode, frame, stage, @as(u32, @bitCast(expected)), @as(u32, @bitCast(actual)), native.failed });
    for (&reference.voice.memory, &native.memory, 0..) |a, b, i| {
        if (a != b) {
            std.debug.print("First different state byte at {x}: {x} vs {x}.\n", .{ i + c.FMPM_DSP_START, a, b });
            break;
        }
    }
    return error.DspMismatch;
}

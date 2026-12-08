//! Exercise program selection and render a Mad Tube breath/legato phrase.
const std = @import("std");
const Engine = @import("engine.zig").Engine;
const sample_rate = @import("engine.zig").sample_rate;
const presets = @import("preset.zig");

pub fn main() !void {
    const allocator = std.heap.page_allocator;
    const args = try std.process.argsAlloc(allocator);
    defer std.process.argsFree(allocator, args);
    if (args.len != 3) return error.ExpectedRomAndWavPath;

    const rom = try std.fs.cwd().readFileAlloc(allocator, args[1], 1 << 20);
    defer allocator.free(rom);
    const engine = try allocator.create(Engine);
    defer allocator.destroy(engine);
    try engine.init(rom);
    for (0..2) |bank| {
        for (0..128) |program| {
            try engine.select(@intCast(bank), @intCast(program));
            const actual = &engine.controller.setup.preset;
            const start = 0x4b048 + (bank * 128 + program) * presets.record_size;
            const expected = rom[start + presets.common_size ..][0..presets.element_size];
            if (!std.mem.eql(u8, &actual.element, expected)) return error.UnexpectedPatch;
        }
    }

    try engine.init(rom);
    if (!std.mem.eql(u8, engine.patchName(), "Mad Tube")) return error.UnexpectedDefaultPatch;

    const file = try std.fs.cwd().createFile(args[2], .{});
    defer file.close();
    var buffer: [4096]u8 = undefined;
    var stream = file.writer(&buffer);
    const writer = &stream.interface;
    const slice_frames = sample_rate / 10;
    const steps = 20;
    const data_size = slice_frames * steps * 2;
    try writer.writeAll("RIFF");
    try writer.writeInt(u32, 36 + data_size, .little);
    try writer.writeAll("WAVEfmt ");
    try writer.writeInt(u32, 16, .little);
    try writer.writeInt(u16, 1, .little);
    try writer.writeInt(u16, 1, .little);
    try writer.writeInt(u32, sample_rate, .little);
    try writer.writeInt(u32, sample_rate * 2, .little);
    try writer.writeInt(u16, 2, .little);
    try writer.writeInt(u16, 16, .little);
    try writer.writeAll("data");
    try writer.writeInt(u32, data_size, .little);

    var peak: f32 = 0;
    var frames: [128]f32 = undefined;
    var timer = try std.time.Timer.start();
    for (0..steps) |step| {
        switch (step) {
            1 => try engine.feed(&.{ 0xb0, 2, 25, 0x90, 60, 96 }),
            3 => try engine.feed(&.{ 0xb0, 2, 60 }),
            5 => try engine.feed(&.{ 0x90, 67, 96 }),
            7 => try engine.feed(&.{ 0xb0, 2, 105 }),
            9 => try engine.feed(&.{ 0xe0, 0, 72 }),
            11 => try engine.feed(&.{ 0x80, 67, 0, 0xe0, 0, 64 }),
            13 => try engine.feed(&.{ 0x80, 60, 0, 0xb0, 2, 0 }),
            else => {},
        }
        var remaining: usize = slice_frames;
        while (remaining != 0) {
            const count = @min(remaining, frames.len);
            try engine.render(frames[0..count]);
            remaining -= count;
            for (frames[0..count]) |sample| {
                if (step == 0 and sample != 0) return error.UnexpectedIdleAudio;
                peak = @max(peak, @abs(sample));
                const pcm: i16 = @intFromFloat(std.math.clamp(sample, -1.0, 1.0) * 32767);
                try writer.writeInt(i16, pcm, .little);
            }
        }
    }
    try writer.flush();
    if (peak < 0.001) return error.SilentRender;
    std.debug.print("Selected 256 factory patches. {d} bytes of engine state. Mad Tube peak {d:.3}, rendered in {d:.3} s.\n", .{
        @sizeOf(Engine), peak, @as(f64, @floatFromInt(timer.read())) / std.time.ns_per_s,
    });
}

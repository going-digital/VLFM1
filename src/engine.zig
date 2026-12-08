//! Live, mono VL tone engine using the recovered controller and synthesis.
const std = @import("std");
const runtime = @import("midi_scheduler.zig");
const Voice = @import("voice.zig").Voice;
const Value = @import("numeric.zig").Value;
const bridge = @import("coefficient_bridge.zig");
const routing = @import("routing.zig");
const eq = @import("eq_bank.zig");
const biquad = @import("biquad_coefficients.zig");

pub const sample_rate: u32 = 44_100;
const control_rate = 200;

pub const Engine = struct {
    controller: runtime.Controller,
    voice: Voice,
    route: routing.Routing = .{ .selected = .main, .modulation = .main },
    eq_previous: [5]?eq.Parameters = @splat(null),
    cursor: u32 = 0,
    control_phase: u32 = sample_rate,

    pub fn init(self: *Engine, rom: []const u8) !void {
        self.* = .{ .controller = try runtime.Controller.init(rom), .voice = try Voice.init(1, 53, .down) };
        self.voice.backend = .native_f64;
        try self.apply(try self.controller.configuration(false));
    }

    pub fn feed(self: *Engine, bytes: []const u8) !void {
        var writes: runtime.Buffer = undefined;
        for (bytes) |byte| {
            const update = try self.controller.feed(byte, &writes);
            try self.apply(update);
            if (update.rephase) self.control_phase = 0;
        }
    }

    pub fn select(self: *Engine, bank: u1, program: u7) !void {
        try self.feed(&.{ 0xb0, 0, 33, 0xb0, 32, bank, 0xc0, program });
    }

    pub fn patchName(self: *const Engine) []const u8 {
        return self.controller.setup.preset.name();
    }

    pub fn prepareFrame(self: *Engine) !void {
        if (self.control_phase >= sample_rate) {
            var writes: runtime.Buffer = undefined;
            self.control_phase -= sample_rate;
            try bridge.deliver(&self.voice, try self.controller.tick(&writes));
            try self.refreshEq();
        }
    }

    pub fn advanceClock(self: *Engine) void {
        self.cursor -%= 1;
        self.control_phase += control_rate;
    }

    pub fn render(self: *Engine, output: []f32) !void {
        for (output) |*sample| {
            try self.prepareFrame();
            const tone = (try self.voice.sample(self.cursor)).toFloat();
            self.voice.store(0xc0093db8, @as(u32, @bitCast(tone)), 4);
            const selected = self.route.selected.sample(&self.voice, tone);
            const modulation = self.route.modulation.sample(&self.voice, tone);
            const dry = (try self.voice.monoPost(self.cursor, selected, modulation)).toFloat();
            if (!std.math.isFinite(tone) or !std.math.isFinite(dry)) return error.NonfiniteAudio;
            sample.* = if (self.controller.started) dry else 0;
            self.advanceClock();
        }
    }
    fn apply(self: *Engine, update: runtime.Update) !void {
        if (update.reset) self.voice.reset();
        if (update.initial_bank) |initial| {
            if (self.voice.mode != initial.mode) {
                self.voice.mode = initial.mode;
                self.voice.reset();
            }
            var bank = initial;
            try bridge.initialize(&self.voice, self.controller.rom, &bank);
            self.eq_previous = @splat(null);
        }
        if (update.routing) |route| {
            self.route = route;
            route.apply(&self.voice);
        }
        try bridge.deliver(&self.voice, update.writes);
        for (1..4) |selector| {
            if (update.reset_selectors & (@as(u3, 1) << @as(u2, @intCast(selector - 1))) != 0)
                try routing.Routing.resetSelector(&self.voice, @intCast(selector), true);
        }
        try self.refreshEq();
    }
    fn refreshEq(self: *Engine) !void {
        for (0..5) |band| {
            const settings = eq.parameters(&self.controller.setup.preset, band);
            if (self.eq_previous[band]) |previous| if (std.meta.eql(previous, settings)) continue;
            self.eq_previous[band] = settings;
            const c = biquad.generate(self.controller.rom, settings.frequency, settings.resonance, settings.gain);
            for (c, 0..) |raw, index| {
                var value = Value.fromInt(@as(i32, @bitCast(raw)));
                if (index == 1 or index == 4) value = value.negate();
                const scale = self.voice.arithmetic.fromBits(if (index == 4) 0x2e800000 else 0x30000000, 4); // 2^-34 / 2^-31.
                self.voice.fstore(@intCast(0xc0093cf0 + 20 * band + 4 * index), self.voice.arithmetic.multiply(value, scale), 4);
            }
        }
        if (self.voice.arithmetic.failure != null) return error.NumericFailure;
    }
};

//! Factory-record source for the packed-bank build of the recovered controller.
const bank = @embedFile("factory.bin");
const record_bytes = 0x60e;
const group_bytes = 8 * record_bytes;

extern fn fmpm_patch_read(
    data: [*]const u8,
    size: usize,
    bank_index: c_uint,
    program: c_uint,
    scratch: *[group_bytes]u8,
) ?*const [record_bytes]u8;

pub fn load(bank_index: u1, program: u7, scratch: *[group_bytes]u8) !*const [record_bytes]u8 {
    return fmpm_patch_read(bank, bank.len, bank_index, program, scratch) orelse error.InvalidPackedPreset;
}

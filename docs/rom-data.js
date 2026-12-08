// Data layout of struct fmpm_synth_tables, corresponding to tools/pack_factory.py.
const SYNTH_RANGES = [
  [0xcabbe, 108], [0xcac2a, 29], [0xccf29, 15], [0xccf38, 50], [0xccf6a, 77], [0xccfb7, 21], [0xcd070, 69 * 12],
  [0xce08c, 0x800], [0xdf92c, 0x100],
  [0xd5312, 512], [0xd611a, 512], [0xd6f22, 512], [0xd11a6, 0x3b00],
  [0xce98c, 0x100], [0xdfdf0, 0x80], [0xdfe70, 0x3100],
  [0xcea8c, 0xaaa], [0xcf536, 0x1000], [0xd0536, 0x100],
  [0xdfa2c, 0x100], [0xdfb2c, 0x80], [0xe3070, 0x2e],
  [0xce88c, 0x100], [0xd4d84, 0x100], [0xcd830, 0x5c], [0xcd88c, 0x800],
  [0xe2f70, 0x100], [0xd0e9e, 0x202],
];

function synthTables(rom) {
  const size = SYNTH_RANGES.reduce((sum, [, length]) => sum + length, 0);
  const output = new Uint8Array(size);
  let at = 0;
  for (const [offset, length] of SYNTH_RANGES) {
    output.set(rom.subarray(offset, offset + length), at);
    at += length;
  }
  return output;
}

function xgVoices(rom) {
  const rows = [];
  for (let program = 0; program < 128; program++) {
    const index = rom[0x4977e + program];
    if (index === 255) continue;
    const targets = [];
    let alternates = 0, fallback;
    for (let variant = 0; variant < 8; variant++) {
      const offset = 0x4981a + 2 * (62 * variant + index);
      const flags = rom[offset];
      const slot = 128 * (flags & 15) + rom[offset + 1];
      if (variant === 0) fallback = slot;
      targets.push(flags & 0x10 ? slot : fallback);
      if (flags & 0x20) alternates |= 1 << variant;
    }
    rows.push(program, alternates, ...targets);
  }
  return Uint8Array.from(rows);
}

// The renderer's state coordinates are historical. Build a cold state from
// neutral filter histories, numeric units, and the control-update schedule.
function synthStartup() {
  const initial = new DataView(new ArrayBuffer(5848));
  const post = new DataView(new ArrayBuffer(96));
  const offset = (address) => address >= 0x9cdc8 ? 0x1608 + address - 0x9cdc8 : address - 0x937c0;
  const word = (address, value) => initial.setUint32(offset(address), value, true);
  const scalar = (address, value) => initial.setFloat32(offset(address), value, true);
  const pcm = 2 ** 15;
  const max = 1 - 1 / pcm;

  for (const base of [0x9399c, 0x939a8]) {
    scalar(base, max);
    scalar(base + 4, 0.5);
  }
  word(0x93d9c, 0xffffffff);
  word(0x93dac, 1);
  word(0x93db0, 1);
  word(0x93dec, 44100);
  word(0x93e04, 1);

  const fast = [[130, 1], [165, 1], [117, 1], [74, 1], [138, 1], [106, 2], [7, 1],
    [22, 4], [24, 4], [164, 5], [148, 4], [149, 4], [151, 4], [152, 4]];
  const slow = [115, 10, 11, 19, 145, 95, 6, 132, 112, 131, 133, 126, 146, 18,
    105, 127, 23, 25, 96, 98, 139, 141, 142, 143, 122, 119, 123, 120, 121, 147,
    104, 150, 93, 107, 124, 116, 103, 73, 125, 90, 89, 88, 100, 99, 128, 129, 9, 114, 87];
  // Coefficients outside the smoother schedule are committed immediately
  // by coefficient delivery. Only queued coefficients use target latches.
  const routes = new Uint8Array(initial.buffer, offset(0x93ec0), 166);
  routes.fill(0xff);
  fast.forEach(([parameter, rate], i) => {
    routes[parameter] = rate;
    word(0x93f68 + 8 * i, parameter);
    word(0x93f6c + 8 * i, rate);
  });
  slow.forEach((parameter, i) => {
    routes[parameter] = 7;
    word(0x945c8 + 8 * i, parameter);
    word(0x945cc + 8 * i, 7);
  });
  word(0x94498, 0xc0093fd8);
  word(0x94af8, 0xc0094750);
  word(0x94d4c, 0xc00945c8);
  for (let i = 0; i < 9; i++) {
    scalar(0x945a0 + 4 * i, 1);
    scalar(0x94d00 + 4 * i, 1);
  }

  // Clipping, fixed-point units, nonlinear maps and delay capacity.
  const units = [0, 0.5, 1, 2, -1, max, pcm, 2 * pcm, 2, 4, 16];
  units.forEach((value, i) => scalar(0x94d68 + 4 * i, value));
  for (const [address, value] of [[0x94d98, 16], [0x94da0, 1 / 64], [0x94db0, 0.5], [0x94db8, 2]]) {
    initial.setFloat64(offset(address), value, true);
  }
  scalar(0x94da8, 1 / pcm);
  scalar(0x94dc0, 2048);

  // Starting blend and leak for the excitation and parent reed.
  scalar(0x9ce84, 1 / 16 - 1 / pcm);
  scalar(0x9ce88, 1 / 32 - 1 / pcm);
  scalar(0x9ce8c, -1 / 2048);
  scalar(0x9ce90, max);

  units.forEach((value, i) => post.setFloat32(i * 4, value, true));
  for (const [index, value] of [[13, 11 / 4], [15, 9 / 8], [16, 1 / pcm], [19, 7 / 4], [21, 2], [22, 2048]]) {
    post.setFloat32(index * 4, value, true);
  }
  return [new Uint8Array(initial.buffer), new Uint8Array(post.buffer)];
}

async function pressureWords(wasm) {
  const { instance } = await WebAssembly.instantiate(wasm);
  const { rom_pressure_table: generate, memory } = instance.exports;
  const offset = generate();
  return new Uint8Array(memory.buffer, offset, 0x8000).slice();
}

export async function localAssets(rom, curves, bank, pressure) {
  const [factory_initial, factory_post] = synthStartup();
  const pan = new DataView(new ArrayBuffer(128 * 4));
  const sends = new DataView(new ArrayBuffer(128 * 4));
  for (let i = 0; i < 128; i++) {
    const code = rom[0xc6570 + i];
    pan.setFloat32(4 * i, code === 255 ? 0 : 2 ** ((8 - code) / 16), true);
    // A neutral linear dry/send law for the reconstructed room profile.
    const gain = Math.round(32768 * i / 127);
    sends.setUint16(4 * i, gain, true);
    sends.setUint16(4 * i + 2, gain, true);
  }
  const curveData = new DataView(new ArrayBuffer(curves.length * 6));
  curves.forEach(([start, count, lanes, width], i) => {
    curveData.setUint16(6 * i, start, true);
    curveData.setUint8(6 * i + 2, count);
    curveData.setUint8(6 * i + 3, lanes);
    curveData.setUint8(6 * i + 4, width);
  });
  const length = new DataView(new ArrayBuffer(4));
  length.setUint32(0, bank.length, true);

  return {
    factory_bank: bank,
    factory_bank_size: new Uint8Array(length.buffer),
    factory_initial,
    factory_post,
    factory_breath_curves: rom.subarray(0x49fc7, 0x4b047),
    factory_wx_expand: rom.subarray(0x49e47, 0x49ec7),
    factory_pan_gains: new Uint8Array(pan.buffer),
    factory_volume_codes: rom.subarray(0xc6470, 0xc64f0),
    factory_send_gains: new Uint8Array(sends.buffer),
    factory_xg_voices: xgVoices(rom),
    factory_tables: synthTables(rom),
    patch_curves: new Uint8Array(curveData.buffer),
    rom_pressure: await pressureWords(pressure),
  };
}

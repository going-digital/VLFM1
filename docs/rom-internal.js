// The Factory Set routines at H8 02329C and 001DA4 build these records from the user ROM.
const SLOTS = 64;
const SIZE = 0xa3;

export function packInternal(rom, voices) {
  const recipe = [];
  let source = 0;
  for (let i = 0x49428; i < 0x4959a && rom[i] !== 255; i += 2) {
    const op = rom[i];
    if (op > 4) throw new Error("Invalid Yamaha Internal factory recipe.");
    if (op !== 2) recipe.push([op, op === 0 ? source : rom[i + 1]]);
    if (op === 0 || op === 2) source++;
  }
  if (source !== SIZE || recipe.length !== 0x70) throw new Error("Unexpected Yamaha Internal factory recipe length.");

  const rows = Array.from({ length: SLOTS }, (_, slot) => {
    const bank = rom[0x4929c + 2 * slot], program = rom[0x4929d + 2 * slot];
    const voice = voices[128 * bank + program];
    const payload = new Uint8Array(SIZE);
    const sources = [voice, null, null, [bank], [program]];
    recipe.forEach(([op, value], i) => {
      payload[i] = op === 1 ? value : sources[op][value];
    });
    payload.set(voice.subarray(SIZE + 10, SIZE + 61), 0x70);
    payload[0x0e] += rom[0x4931c + slot];
    const vib = rom.subarray(0x4935c + 3 * slot, 0x4935f + 3 * slot);
    if (vib[0] !== 255) payload.set(vib, 0x1b);
    if (payload.some(value => value > 127)) throw new Error(`Internal slot ${slot + 1} contains non-MIDI data.`);
    return payload;
  });

  const baseline = new Uint8Array(SIZE);
  for (let i = 0; i < SIZE; i++) {
    const counts = new Uint8Array(128);
    for (const row of rows) counts[row[i]]++;
    baseline[i] = counts.indexOf(Math.max(...counts));
  }
  const index = new DataView(new ArrayBuffer(2 * SLOTS));
  const data = [];
  rows.forEach((row, slot) => {
    index.setUint16(2 * slot, data.length, true);
    const mask = new Uint8Array(Math.ceil(SIZE / 8));
    const edits = [];
    row.forEach((value, i) => {
      if (value === baseline[i]) return;
      mask[i >> 3] |= 1 << (i & 7);
      edits.push(value);
    });
    data.push(...mask, ...edits);
  });
  return Uint8Array.from([...baseline, ...new Uint8Array(index.buffer), ...data]);
}

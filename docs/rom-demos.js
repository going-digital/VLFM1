import layout from "./midi-bank-layout.json" with { type: "json" };
import { isBulkReply, packMidiVoice } from "./midi-bank.js";

const SONG_COUNT = 10;
const SCORE_POINTERS = 0xeb1f6;
const NAME_POINTERS = 0xeb21e;
const ROW_BYTES = 20;
const CHANNEL_SIZES = new Map([[0x80, 2], [0x90, 2], [0xb0, 2], [0xc0, 1], [0xd0, 1], [0xe0, 2]]);
const PART_CONTROLLERS = new Map([[7, 0x0b], [71, 0x19], [72, 0x1c], [73, 0x1a], [74, 0x18],
  [91, 0x13], [93, 0x12], [94, 0x14]]);

function decodeScore(rom, start, end) {
  let at = start;
  let tick = 0;
  const events = [];
  const get = () => {
    if (at >= end) throw new Error("The ROM demo has no complete end marker.");
    return rom[at++];
  };
  const data = () => {
    const byte = get();
    if (byte >= 128) throw new Error("Invalid MIDI data in the ROM demo.");
    return byte;
  };
  while (at < end) {
    const offset = at;
    const status = get();
    if (status === 0xf2) return events;
    if (status === 0xf3 || status === 0xf4) {
      let wait = data();
      if (status === 0xf4) wait += 128 * data();
      tick += Math.max(1, wait >> 2);
      continue;
    }
    if (status === 0xf0) {
      while (at < end && rom[at] !== 0xf7) data();
      get();
    } else if (CHANNEL_SIZES.has(status)) {
      for (let i = 0; i < CHANNEL_SIZES.get(status); i++) data();
    } else if (status < 128 || status === 0xf1 || status === 0xff) {
      // The H8 sequence reader skips these header/padding bytes.
      continue;
    } else {
      throw new Error(`Unsupported ROM demo command ${status.toString(16)}.`);
    }
    events.push({ tick, message: rom.subarray(offset, at) });
  }
  throw new Error("The ROM demo has no end marker.");
}

const voiceMode = message => message[4] === 0 && message[5] === 0 && message[6] === 0x7e;

function playbackScore(events) {
  let tick = 0;
  let count = 0;
  const score = [];
  for (const event of events) {
    const [status, a, b] = event.message;
    if (status === 0xf0 && (b === 0 || voiceMode(event.message))) continue;
    let delta = event.tick - tick;
    while (delta >= 128) {
      score.push((delta & 127) | 128);
      delta >>>= 7;
    }
    score.push(delta);
    if (status === 0xf0) {
      if (a !== 0x43 || b !== 0x10 || event.message[3] !== 0x57 || ![9, 10].includes(event.message.length)) {
        throw new Error("Unsupported parameter change in the ROM demo.");
      }
      score.push(status, event.message.length, ...event.message);
    } else if (status === 0xb0) {
      score.push(a, b);
    } else if (status === 0x80) {
      if (b === 0) score.push(status, a);
      else score.push(0x81, a, b);
    } else {
      score.push(...event.message);
    }
    tick = event.tick;
    count++;
  }
  if (!count || count > 0xffff) throw new Error("Invalid ROM demo event count.");
  return { score: Uint8Array.from(score), events: count };
}

function temporaryVoice(events, maps) {
  if (!events.some(({ message: m }) => m[0] === 0xf0 && m[2] === 0 && m[6] === 0x20)) return null;
  const sections = {
    header: new Uint8Array(15), part: new Uint8Array(108), effects: new Uint8Array(104), element: new Uint8Array(0x56b),
  };
  const received = new Set();
  for (const { message } of events) {
    const [status, a, b] = message;
    if (status === 0x90 && b) break;
    if (status === 0xb0) {
      if (PART_CONTROLLERS.has(a)) sections.part[PART_CONTROLLERS.get(a)] = b;
      else if (a === 65 || a === 121) sections.part[0x60] = Number(a === 65 && b >= 64);
    }
    if (status !== 0xf0) continue;
    const bulk = b === 0;
    if (!bulk && voiceMode(message)) continue;
    const [region, high, low] = message.subarray(bulk ? 6 : 4);
    const address = high * 128 + low;
    const values = message.subarray(bulk ? 9 : 7, bulk ? -2 : -1);
    const block = layout.find(({ address: [r, h, l], size }) => r === region && h * 128 + l <= address &&
      address + values.length <= h * 128 + l + size);
    if (!block || (bulk && !isBulkReply(message, 0, block))) {
      throw new Error("Invalid voice setup in the ROM demo.");
    }
    if (bulk) received.add(block);
    if (block.section) {
      const [, h, l] = block.address;
      sections[block.section].set(values, block.offset + address - (128 * h + l));
    }
  }
  if (layout.some(block => block.section && !received.has(block))) {
    throw new Error("Incomplete temporary voice in the ROM demo.");
  }
  return packMidiVoice(sections, maps);
}

export function readRomDemos(rom) {
  const view = new DataView(rom.buffer, rom.byteOffset, rom.byteLength);
  const maps = rom.subarray(0xccf29, 0xccf29 + 0xa3);
  const demos = Array.from({ length: SONG_COUNT }, (_, i) => {
    const start = view.getUint32(SCORE_POINTERS + 4 * i);
    const end = i + 1 < SONG_COUNT ? view.getUint32(SCORE_POINTERS + 4 * (i + 1)) : SCORE_POINTERS;
    const nameAt = view.getUint32(NAME_POINTERS + 4 * i);
    const raw = rom.subarray(nameAt, nameAt + 9);
    const zero = raw.indexOf(0);
    let length = zero < 0 ? raw.length : zero;
    while (length && raw[length - 1] === 32) length--;
    const name = raw.subarray(0, length);
    if (!name.length || name.some(byte => byte < 32 || byte > 126) || start >= end || end > rom.length) {
      throw new Error(`Invalid directory entry for ROM demo ${i + 1}.`);
    }
    const events = decodeScore(rom, start, end);
    return { name, ...playbackScore(events), voice: temporaryVoice(events, maps) };
  });
  const size = demos.reduce((sum, { score, voice }) => sum + score.length + (voice?.length ?? 0), 0);
  return { demos, size };
}

export function appendRomDemos(bank, { demos, size }) {
  const storage = new Uint8Array(bank.length + size);
  storage.set(bank);
  const directory = new DataView(new ArrayBuffer(ROW_BYTES * SONG_COUNT));
  const names = new Uint8Array(directory.buffer);
  let offset = bank.length;
  for (const [i, { name, events, score, voice }] of demos.entries()) {
    const row = ROW_BYTES * i;
    names.set(name, row);
    directory.setUint16(row + 10, events, true);
    directory.setUint32(row + 12, offset, true);
    storage.set(score, offset);
    offset += score.length;
    if (voice) {
      directory.setUint32(row + 16, offset, true);
      storage.set(voice, offset);
      offset += voice.length;
    }
  }
  return { factory_bank: storage, demo_songs: new Uint8Array(directory.buffer) };
}

// VL70-m record layout and ZX0 filters also used by tools/pack_zx0_presets.py.
import { sha256hex } from "./vendor/fm1-base/fm1pkg.js";

const ROM_BYTES = 1 << 20;
const BANK_START = 0x4b048;
export const VOICE_BYTES = 0x60e;
export const ROM_VOICES = 256;
export const WINDLIST_VOICES = 37;
export const VOICE_COUNT = ROM_VOICES + WINDLIST_VOICES;
const BANK_END = BANK_START + ROM_VOICES * VOICE_BYTES;
const INDEX_BYTES = (VOICE_COUNT + 1) * 4;
const NONBANK_SHA = "93d674ab85fea319dd783a5cf76c270be5f849450f0b8a1d61b86a2107f0c2c0";
const WINDLIST_SHA = "3a72eb76f66086e60dece6fcbdfbff7686aa1a4c23b4a9aaa33eac4d4be4b4ad";
const COMMON = 0xa3;
const TUNING = COMMON + 0x3eb;
const DETUNE = COMMON + 0x4eb;
const FORMATS = [[1,1], [1,1], [1,2], [1,2], [2,1], [2,1], [2,2], [2,2],
  [1,2], [1,2], [2,2], [2,2], [1,2], [2,2], [2,2]];
const text = new TextDecoder("ascii");

export async function normalizeRom(bytes) {
  if (bytes.length !== ROM_BYTES) throw new Error("Choose a raw 1 MiB VL-70m ROM dump.");
  const image = bytes.slice();
  for (const order of ["CPU byte order", "word-swapped byte order"]) {
    const nonBank = new Uint8Array(ROM_BYTES - (BANK_END - BANK_START));
    nonBank.set(image.subarray(0, BANK_START));
    nonBank.set(image.subarray(BANK_END), BANK_START);
    if (await sha256hex(nonBank) === NONBANK_SHA) return { image, order };
    if (order === "CPU byte order") {
      for (let i = 0; i < image.length; i += 2) {
        image[i] = bytes[i + 1];
        image[i + 1] = bytes[i];
      }
    }
  }
  throw new Error("This ROM differs from the supported VL-70m revision outside the two preset banks.");
}

export function recordsIn(bytes, start, count) {
  return Array.from({ length: count }, (_, i) => bytes.subarray(start + i * VOICE_BYTES, start + (i + 1) * VOICE_BYTES));
}

export async function readRomBanks(bytes) {
  const { image, order } = await normalizeRom(bytes);
  const voices = recordsIn(image, BANK_START, ROM_VOICES);
  return { image, order, voices };
}

export function replaceRomBanks(base, voices) {
  if (voices.length !== ROM_VOICES || voices.some(voice => voice.length !== VOICE_BYTES)) {
    throw new Error("The ROM needs two complete banks of 128 native voice records.");
  }
  checkPresets(voices);
  const image = base.image.slice();
  voices.forEach((voice, i) => image.set(voice, BANK_START + i * VOICE_BYTES));
  if (base.order === "word-swapped byte order") {
    for (let i = 0; i < image.length; i += 2) {
      const high = image[i];
      image[i] = image[i + 1];
      image[i + 1] = high;
    }
  }
  return image;
}

export async function loadVoices(rom, library) {
  const { image, order } = await normalizeRom(rom);
  const voices = [...recordsIn(image, BANK_START, ROM_VOICES), ...await loadWindlist(library)];
  return { voices, order, curves: curveLayout(image.subarray(0xcd070, 0xcd070 + 69 * 12)), image };
}

export async function loadWindlist(library) {
  // The released library is in the published preset order. Pin it so the
  // dedicated bank has the same order on the hardware and in the browser.
  if (library.length !== 0xc00 + WINDLIST_VOICES * VOICE_BYTES || await sha256hex(library) !== WINDLIST_SHA) {
    throw new Error("Choose the original 37-voice BEST-OF.LIB from Norton Music.");
  }
  return recordsIn(library, 0xc00, WINDLIST_VOICES);
}

export function curveLayout(descriptors) {
  const curves = [];
  for (let row = 0; row < descriptors.length; row += 12) {
    const [lanes, width] = FORMATS[descriptors[row + 2]];
    const start = COMMON + 256 * descriptors[row] + descriptors[row + 1] + lanes * width;
    curves.push([start, descriptors[row + 3], lanes, width]);
  }
  return curves;
}

function pair(hi, lo) {
  return ((hi & 127) << 7) | (lo & 127);
}

function storePair(output, at, lowAt, hi, lo, value) {
  output[at] = (hi & 128) | (value >> 7);
  output[lowAt] = (lo & 128) | (value & 127);
}

function zigzag(delta, half) {
  const signed = ((delta + half) & (2 * half - 1)) - half;
  return signed < 0 ? -2 * signed - 1 : 2 * signed;
}

function unzigzag(delta) {
  return delta & 1 ? -(delta >> 1) - 1 : delta >> 1;
}

function filterVoice(voice, curves, restore) {
  const out = voice.slice();
  for (const [start, count, lanes, width] of curves) {
    let pos = start;
    let key = 0;
    const last = [0, 0];
    for (let i = 0; i < count; i++) {
      const current = voice[pos];
      out[pos++] = (restore ? current + key : current - key) & 255;
      key = restore ? (current + key) & 255 : current;
      for (let lane = 0; lane < lanes; lane++, pos += width) {
        const mask = width === 1 ? 255 : 16383;
        const current = width === 1 ? voice[pos] : pair(voice[pos], voice[pos + 1]);
        const value = (restore ? current + last[lane] : current - last[lane]) & mask;
        if (width === 1) out[pos] = value;
        else storePair(out, pos, pos + 1, voice[pos], voice[pos + 1], value);
        last[lane] = restore ? value : current;
      }
    }
  }
  let tuning = 0;
  let detune = 0;
  for (let key = 0; key < 128; key++) {
    const hi = voice[TUNING + (restore ? key : 2 * key)];
    const lo = voice[TUNING + (restore ? 128 + key : 2 * key + 1)];
    const word = pair(hi, lo);
    const note = voice[DETUNE + key];
    if (restore) {
      tuning = (tuning + unzigzag(word)) & 16383;
      detune = (detune + unzigzag(note)) & 255;
      storePair(out, TUNING + 2 * key, TUNING + 2 * key + 1, hi, lo, tuning);
      out[DETUNE + key] = detune;
    } else {
      storePair(out, TUNING + key, TUNING + 128 + key, hi, lo, zigzag(word - tuning, 8192));
      out[DETUNE + key] = zigzag(note - detune, 128);
      tuning = word;
      detune = note;
    }
  }
  return out;
}

export async function loadCodec(wasm) {
  const { instance } = await WebAssembly.instantiate(wasm);
  const api = instance.exports;
  api._initialize();
  const bound = api.salvador_get_max_compressed_size(VOICE_BYTES);
  const input = api.malloc(bound);
  const output = api.malloc(bound);
  if (!input || !output) throw new Error("The preset compressor ran out of memory.");
  return {
    encode(voice) {
      new Uint8Array(api.memory.buffer, input, voice.length).set(voice);
      const size = api.salvador_compress(input, output, voice.length, bound, 1, 0, 0, 0, 0);
      if (size <= 0 || size > bound) throw new Error("The preset could not be compressed.");
      return new Uint8Array(api.memory.buffer, output, size).slice();
    },
    decode(stream) {
      if (!stream.length || stream.length > bound) throw new Error("Invalid ZX0 preset length.");
      new Uint8Array(api.memory.buffer, input, stream.length).set(stream);
      const size = api.salvador_decompress(input, output, stream.length, VOICE_BYTES, 0, 1);
      if (size !== VOICE_BYTES) throw new Error("The ZX0 preset did not decode to a complete voice.");
      return new Uint8Array(api.memory.buffer, output, size).slice();
    },
    close() {
      api.free(input);
      api.free(output);
    },
  };
}

export function decodeBank(bank, curves, codec) {
  const index = new DataView(bank.buffer, bank.byteOffset, INDEX_BYTES);
  const offsets = Array.from({ length: VOICE_COUNT + 1 }, (_, i) => index.getUint32(i * 4, true));
  if (offsets[0] || offsets[VOICE_COUNT] !== bank.length - INDEX_BYTES ||
      offsets.slice(1).some((offset, i) => offset <= offsets[i] || offset > bank.length - INDEX_BYTES)) {
    throw new Error("Invalid ZX0 preset index.");
  }
  return offsets.slice(0, -1).map((offset, i) => {
    const stream = bank.subarray(INDEX_BYTES + offset, INDEX_BYTES + offsets[i + 1]);
    return { stream, record: filterVoice(codec.decode(stream), curves, true) };
  });
}

function sameVoice(left, right) {
  return left.every((byte, i) => byte === right[i]);
}

export function packBank(voices, originals, curves, codec, capacity, progress) {
  const bank = new Uint8Array(capacity);
  const index = new DataView(bank.buffer, 0, INDEX_BYTES);
  let pos = INDEX_BYTES;
  for (const [i, voice] of voices.entries()) {
    const original = originals?.[i];
    const stream = original && sameVoice(voice, original.record)
      ? original.stream : codec.encode(filterVoice(voice, curves, false));
    if (pos + stream.length > capacity) {
      throw new Error(`These 293 presets exceed the ${capacity.toLocaleString()}-byte bank slot. Use a native VLFM1 build with a larger bank slot.`);
    }
    bank.set(stream, pos);
    pos += stream.length;
    index.setUint32((i + 1) * 4, pos - INDEX_BYTES, true);
    if ((i + 1) % 16 === 0 || i + 1 === voices.length) progress(i + 1, voices.length);
  }
  const packed = bank.subarray(0, pos);
  const restored = decodeBank(packed, curves, codec);
  if (restored.some(({ record }, i) => !sameVoice(record, voices[i]))) {
    throw new Error("Preset round-trip verification failed.");
  }
  return packed;
}

export function checkPresets(voices, originals) {
  // Common bytes 65–162 are the persisted effect configuration. The pinned template
  // already covers both stock captures and the fallback paths used by its Windlist.
  const effects = (voice) => voice.subarray(65, 163).join(",");
  const known = originals && new Set(originals.map(({ record }) => effects(record)));
  const warnings = [];
  for (const [i, voice] of voices.entries()) {
    const name = text.decode(voice.subarray(0, 8)).trimEnd();
    const slot = i < ROM_VOICES ? `Preset ${1 + (i >> 7)}:${1 + (i & 127)}` : `Windlist ${1 + i - ROM_VOICES}`;
    if (voice.subarray(0, 8).some((byte) => byte < 32 || byte > 126)) {
      throw new Error(`${slot} has an unsupported voice name.`);
    }
    const element = voice.subarray(COMMON);
    if (element[0x2a0] > 3 || element[0x5f] > 22 || element[0x2a1] > 5 || element[0x2c1] > 5 ||
        element[0x42] > element[0x43] || element[0x43] > 127) {
      throw new Error(`${slot} ${name} has unsupported model or note range data.`);
    }
    if (known && !known.has(effects(voice))) warnings.push(`${slot} ${name}`);
  }
  return warnings;
}

import { readMidiBank, isBulkReply, CAPTURE_BYTES } from "./midi-bank.js";
import { readInternalDump } from "./internal-sysex.js";
import { checkPresets, recordsIn, VOICE_BYTES } from "./rom-patches.js";

export const COMMON_BYTES = 0xa3;
export const ELEMENT_BYTES = VOICE_BYTES - COMMON_BYTES;
export const MAX_VOICES = 512;

export const voiceName = (voice) => String.fromCharCode(...voice.subarray(0, 8)).trimEnd();
export const presetMaps = (image) => ({
  part: image.subarray(0xccf38, 0xccf38 + 50),
  effects: image.subarray(0xccf6a, 0xccf6a + 98),
});

function validate(records) {
  if (!records.length || records.length > MAX_VOICES ||
      records.some(voice => voice.length < VOICE_BYTES || voice.length > VOICE_BYTES + 128)) {
    throw new Error("This file does not contain complete VL voices.");
  }
  checkPresets(records);
  return records;
}

export function saveVoiceFile(name, voices) {
  validate(voices);
  return new Blob([JSON.stringify({
    format: "VLFM1 voice bank", version: 1, name,
    voices: voices.map(voice => btoa(String.fromCharCode(...voice))),
  }, null, 2) + "\n"], { type: "application/json" });
}

export function saveCustomSysex(voice) {
  if (voice.length !== VOICE_BYTES || voice.some(byte => byte > 127)) {
    throw new Error("Save this voice as .vlvoice to preserve its FM-1 extensions or non-MIDI data bytes.");
  }
  const frames = [voice.subarray(0, COMMON_BYTES), voice.subarray(COMMON_BYTES)].map((block, i) => {
    const head = [0xf0, 0x43, 0, 0x57, block.length >> 7, block.length & 127, 0x30 + i, 0, 0];
    const checksum = -[...head.slice(4), ...block].reduce((sum, byte) => sum + byte, 0) & 127;
    return Uint8Array.of(...head, ...block, checksum, 0xf7);
  });
  return new Blob(frames, { type: "application/octet-stream" });
}

function loadVoiceFile(bytes) {
  const content = JSON.parse(new TextDecoder().decode(bytes));
  if (content.format !== "VLFM1 voice bank" || content.version !== 1 || !Array.isArray(content.voices) ||
      content.voices.length > MAX_VOICES || content.voices.some(voice =>
        typeof voice !== "string" || voice.length > Math.ceil((VOICE_BYTES + 128) / 3) * 4)) {
    throw new Error("Unsupported VLFM1 voice file.");
  }
  return {
    name: typeof content.name === "string" ? content.name.trim().slice(0, 80) : "",
    records: content.voices.map(voice => Uint8Array.from(atob(voice), char => char.charCodeAt(0))),
  };
}

export function customBlock(frame) {
  const section = frame[6] - 0x30;
  const slot = frame[8];
  if (!(section === 0 || section === 1) || slot >= 6) return null;
  const size = section === 0 ? COMMON_BYTES : ELEMENT_BYTES;
  if (!isBulkReply(frame, frame[2], { address: [0x30 + section, 0, slot], size })) {
    throw new Error("A Yamaha Custom block failed its address, length or checksum check.");
  }
  return { slot, section, bytes: frame.slice(9, -2) };
}

export function readCustomDump(bytes) {
  const slots = new Map();
  for (let at = 0; at < bytes.length;) {
    if (bytes[at] >= 0xf8) { at++; continue; }
    const size = ((bytes[at + 4] & 127) << 7) | (bytes[at + 5] & 127);
    const end = at + size + 11;
    if (bytes[at] !== 0xf0 || end > bytes.length || bytes[end - 1] !== 0xf7) {
      throw new Error("Expected a raw Yamaha Custom voice dump (.syx).");
    }
    const block = customBlock(bytes.subarray(at, end));
    if (!block) throw new Error("This SysEx is not a Yamaha Custom voice dump.");
    let slot = slots.get(block.slot);
    if (!slot) slots.set(block.slot, slot = []);
    if (slot[block.section]) throw new Error(`Duplicate block for Custom ${block.slot + 1}.`);
    slot[block.section] = block.bytes;
    at = end;
  }
  return [...slots].sort(([a], [b]) => a - b).map(([slot, blocks]) => {
    if (!blocks[0] || !blocks[1]) throw new Error(`Custom ${slot + 1} is missing its Common or Element block.`);
    const voice = new Uint8Array(VOICE_BYTES);
    voice.set(blocks[0]);
    voice.set(blocks[1], COMMON_BYTES);
    return voice;
  });
}

export async function readVoiceFile(file, rom) {
  if (file.size > 2 * 1024 * 1024) throw new Error("This voice file is too large.");
  const bytes = new Uint8Array(await file.arrayBuffer());
  let name = file.name.replace(/\.[^.]+$/, "");
  let records;
  if (/\.vl(bank|voice)$/i.test(file.name)) {
    const stored = loadVoiceFile(bytes);
    name = stored.name || name;
    records = stored.records;
  } else if (/\.lib$/i.test(file.name)) {
    const count = (bytes.length - 0xc00) / VOICE_BYTES;
    if (!Number.isInteger(count) || count < 1 || count > MAX_VOICES) throw new Error("Unrecognized Yamaha .LIB layout.");
    records = recordsIn(bytes, 0xc00, count);
  } else if (/\.syx$/i.test(file.name)) {
    if (bytes.length === CAPTURE_BYTES) {
      if (!rom) throw new Error("Load a VL-70m ROM before importing a preset MIDI capture.");
      const tables = new Uint8Array(300);
      tables.set(rom.image.subarray(0xccf29, 0xccf29 + 65), 137);
      tables.set(rom.image.subarray(0xccf6a, 0xccf6a + 98), 202);
      records = readMidiBank(bytes, tables);
    } else {
      const internal = readInternalDump(bytes);
      if (internal) return { name, records: internal, native: true };
      records = readCustomDump(bytes);
    }
  } else {
    throw new Error("Choose a .vlbank, .vlvoice, .lib or .syx file.");
  }
  return { name, records: validate(records) };
}

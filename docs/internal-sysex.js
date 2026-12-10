import { isBulkReply } from "./midi-bank.js";

export const INTERNAL_SLOTS = 64;
export const INTERNAL_ADDRESS = 0x40;
const PAYLOAD_BYTES = 0xa3;
const FRAME_BYTES = PAYLOAD_BYTES + 11;

export function isInternalHeader(frame, device = frame[2]) {
  return frame[0] === 0xf0 && frame[1] === 0x43 && device < 16 && frame[2] === device &&
    frame[3] === 0x57 && frame[6] === INTERNAL_ADDRESS;
}

export function decodeInternal(frame) {
  const device = frame[2], slot = frame[8];
  if (!(slot < INTERNAL_SLOTS) || frame.subarray(4, -1).some(byte => byte > 127) ||
      !isBulkReply(frame, device, { address: [INTERNAL_ADDRESS, 0, slot], size: PAYLOAD_BYTES })) {
    throw new Error("A Yamaha INTERNAL block failed its address, length or checksum check.");
  }
  return { device, slot, payload: frame.slice(9, -2) };
}

export function encodeInternal({ payload, slot, device }) {
  if (!Number.isInteger(device) || device < 0 || device > 15 ||
      !Number.isInteger(slot) || slot < 0 || slot >= INTERNAL_SLOTS ||
      payload.length !== PAYLOAD_BYTES || payload.some(byte => byte > 127)) {
    throw new Error("Invalid Yamaha INTERNAL device, slot or payload.");
  }
  const frame = new Uint8Array(FRAME_BYTES);
  frame.set([0xf0, 0x43, device, 0x57, PAYLOAD_BYTES >> 7, PAYLOAD_BYTES & 127, INTERNAL_ADDRESS, 0, slot]);
  frame.set(payload, 9);
  frame[FRAME_BYTES - 2] = -frame.subarray(4, -2).reduce((sum, byte) => sum + byte, 0) & 127;
  frame[FRAME_BYTES - 1] = 0xf7;
  return frame;
}

export function readInternalDump(bytes) {
  // A raw MIDI recording can contain interleaved System Real-Time bytes.
  const frames = bytes.filter(byte => byte < 0xf8);
  if (!isInternalHeader(frames)) return null;
  const records = new Map();
  for (let at = 0; at < frames.length; at += FRAME_BYTES) {
    const record = decodeInternal(frames.subarray(at, at + FRAME_BYTES));
    if (records.has(record.slot)) throw new Error(`Duplicate INTERNAL slot ${record.slot + 1}.`);
    records.set(record.slot, record);
  }
  return [...records.values()];
}

export const saveInternalDump = records =>
  new Blob(records.map(encodeInternal), { type: "application/octet-stream" });

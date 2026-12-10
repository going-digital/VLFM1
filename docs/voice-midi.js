import { VOICE_BYTES } from "./rom-patches.js";
import { decodeInternal, encodeInternal, INTERNAL_ADDRESS, INTERNAL_SLOTS, isInternalHeader } from "./internal-sysex.js";

const signature = [0xf0, 0x7d, 0x56, 0x4c, 2];

function exchange(input, output, message, matches, signal, timeoutMessage, timeout = 900) {
  signal.throwIfAborted();
  if (input.state === "disconnected" || output.state === "disconnected") {
    throw new Error("A MIDI port disconnected.");
  }
  return new Promise((resolve, reject) => {
    function finish(error, frame) {
      clearTimeout(timer);
      input.removeEventListener("midimessage", onMidi);
      input.removeEventListener("statechange", onState);
      output.removeEventListener("statechange", onState);
      signal.removeEventListener("abort", onAbort);
      if (error) reject(error);
      else resolve(frame);
    }
    function onMidi({ data }) {
      if (matches(data)) finish(null, data);
    }
    function onState() {
      if (input.state === "disconnected" || output.state === "disconnected") finish(new Error("A MIDI port disconnected."));
    }
    function onAbort() { finish(signal.reason); }
    const timer = setTimeout(() => finish(new DOMException(timeoutMessage, "TimeoutError")), timeout);
    input.addEventListener("midimessage", onMidi);
    input.addEventListener("statechange", onState);
    output.addEventListener("statechange", onState);
    signal.addEventListener("abort", onAbort, { once: true });
    try { output.send(message); }
    catch (error) { finish(error); }
  });
}

function request(input, output, bank, program, offset, signal) {
  const address = [bank, program, offset >> 7, offset & 127];
  return exchange(input, output, [0xf0, 0x7d, 0x56, 0x4c, 1, ...address, 0xf7],
    frame => signature.every((byte, i) => frame[i] === byte) && address.every((byte, i) => frame[5 + i] === byte),
    signal, "The FM-1 did not reply. Use a ROM-only VLFM1 build with voice export and USB device mode.");
}

function decode(frame) {
  if (frame.length < 15 || frame.at(-1) !== 0xf7 || frame.subarray(1, -1).some(byte => byte > 127) ||
      (frame.subarray(4, -1).reduce((sum, byte) => sum + byte, 0) & 127)) {
    throw new Error("Invalid FM-1 voice reply checksum or framing.");
  }
  const status = frame[9];
  const total = frame[10] * 128 + frame[11];
  const count = frame[12];
  if (count > 49 || frame.length !== 15 + count + Math.ceil(count / 7)) throw new Error("Invalid FM-1 reply length.");
  if (status === 1 && !total && !count) return null;
  if (status || !count || total < VOICE_BYTES || total > VOICE_BYTES + 128) {
    throw new Error("The FM-1 could not return a complete voice.");
  }
  const bytes = new Uint8Array(count);
  let at = 13;
  for (let i = 0; i < count;) {
    const mask = frame[at++];
    for (let bit = 0; bit < 7 && i < count; bit++, i++) bytes[i] = frame[at++] | (((mask >> bit) & 1) << 7);
  }
  return { total, bytes };
}

export async function readFm1Voice(input, output, bank, program, signal) {
  let result;
  for (let offset = 0; !result || offset < result.length;) {
    let frame;
    try { frame = await request(input, output, bank, program, offset, signal); }
    catch (error) {
      if (error.name !== "TimeoutError") throw error;
      frame = await request(input, output, bank, program, offset, signal);
    }
    const reply = decode(frame);
    if (!reply && !offset) return null;
    if (!reply) throw new Error("The FM-1 voice disappeared during capture.");
    if (!result) result = new Uint8Array(reply.total);
    if (result.length !== reply.total || offset + reply.bytes.length > result.length) {
      throw new Error("The FM-1 changed the exported voice mid-transfer.");
    }
    result.set(reply.bytes, offset);
    offset += reply.bytes.length;
  }
  return result;
}

export async function readInternalSlot(input, output, slot, device, signal) {
  const request = () => exchange(input, output, [0xf0, 0x43, 0x20 | device, 0x57, INTERNAL_ADDRESS, 0, slot, 0xf7],
    frame => isInternalHeader(frame, device) && frame[8] === slot, signal,
    `No native reply for INTERNAL slot ${slot + 1}. Check the MIDI ports and SysEx settings. On VLFM1, Windlist-based slots use portable export.`, 1200);
  let frame;
  try { frame = await request(); }
  catch (error) {
    if (error.name !== "TimeoutError") throw error;
    frame = await request();
  }
  return decodeInternal(frame);
}

export function receiveInternalDump(input, device, signal, progress) {
  signal.throwIfAborted();
  return new Promise((resolve, reject) => {
    const records = new Map();
    let pause;
    function finish(error) {
      clearTimeout(timeout);
      clearTimeout(pause);
      input.removeEventListener("midimessage", onMidi);
      input.removeEventListener("statechange", onState);
      signal.removeEventListener("abort", onAbort);
      if (error) reject(error);
      else resolve([...records.values()]);
    }
    function onAbort() { finish(signal.reason); }
    function onState() {
      if (input.state === "disconnected") finish(new Error("The MIDI input disconnected."));
    }
    function onMidi({ data }) {
      if (!isInternalHeader(data, device)) return;
      try {
        const record = decodeInternal(data);
        if (records.has(record.slot)) throw new Error(`Duplicate INTERNAL slot ${record.slot + 1}.`);
        records.set(record.slot, record);
        progress(records.size);
        clearTimeout(pause);
        if (records.size === INTERNAL_SLOTS) finish();
        else pause = setTimeout(() => finish(), 1500);
      } catch (error) { finish(error); }
    }
    const timeout = setTimeout(() => finish(new Error("No complete Yamaha INTERNAL dump arrived.")), 45000);
    input.addEventListener("midimessage", onMidi);
    input.addEventListener("statechange", onState);
    signal.addEventListener("abort", onAbort, { once: true });
    onState();
  });
}

export async function writeInternalSlot(input, output, record, slot, device, signal) {
  signal.throwIfAborted();
  if (input.state === "disconnected" || output.state === "disconnected") {
    throw new Error("A MIDI port disconnected.");
  }
  output.send(encodeInternal({ ...record, slot, device }));
  // Respect the bulk dump interval and let VLFM1 finish its flash commit before reading back.
  await new Promise(resolve => setTimeout(resolve, 200));
  const actual = await readInternalSlot(input, output, slot, device, signal);
  if (!record.payload.every((byte, i) => byte === actual.payload[i])) {
    throw new Error(`INTERNAL slot ${slot + 1} did not read back as sent. Check the destination and its referenced model.`);
  }
}

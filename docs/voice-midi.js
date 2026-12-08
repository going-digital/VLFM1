import { VOICE_BYTES } from "./rom-patches.js";

const signature = [0xf0, 0x7d, 0x56, 0x4c, 2];

function request(input, output, bank, program, offset, signal) {
  signal.throwIfAborted();
  const address = [bank, program, offset >> 7, offset & 127];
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
      if (signature.every((byte, i) => data[i] === byte) &&
          address.every((byte, i) => data[5 + i] === byte)) finish(null, data);
    }
    function onState() {
      if (input.state === "disconnected" || output.state === "disconnected") finish(new Error("The FM-1 disconnected."));
    }
    function onAbort() { finish(signal.reason); }
    const timer = setTimeout(() => finish(new DOMException(
      "The FM-1 did not reply. Use a ROM-only VLFM1 build with voice export and USB device mode.", "TimeoutError")), 900);
    input.addEventListener("midimessage", onMidi);
    input.addEventListener("statechange", onState);
    output.addEventListener("statechange", onState);
    signal.addEventListener("abort", onAbort, { once: true });
    try { output.send([0xf0, 0x7d, 0x56, 0x4c, 1, ...address, 0xf7]); }
    catch (error) { finish(error); }
  });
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

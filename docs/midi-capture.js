import layout from "./midi-bank-layout.json" with { type: "json" };
import { CAPTURE_BYTES, isBulkReply, yamahaChecksum } from "./midi-bank.js";
import { sha256hex } from "./vendor/fm1-base/fm1pkg.js";

const PRESET_COUNT = 256;
const HEADER = 0;
const PART = 1;
const ELEMENT = layout.length - 1;
const REQUEST_ORDER = [PART, HEADER, ...layout.slice(2).map((_, i) => i + 2)];
const ANDEAN = { bank: 1, program: 58, name: "Andean  " };
const ANDEAN_NORMALIZED = "87ba25e289f2ffe31087802e6bb9a0ff1b8b961413cdb024108ee5bbaccd8f33";

function wait(ms, signal) {
  signal.throwIfAborted();
  return new Promise((resolve, reject) => {
    const stop = () => {
      clearTimeout(timer);
      reject(signal.reason);
    };
    const timer = setTimeout(() => {
      signal.removeEventListener("abort", stop);
      resolve();
    }, ms);
    signal.addEventListener("abort", stop, { once: true });
  });
}

function exchange(input, output, request, matches, signal) {
  signal.throwIfAborted();
  return new Promise((resolve, reject) => {
    function finish(error, data) {
      clearTimeout(timer);
      input.removeEventListener("midimessage", onMessage);
      input.removeEventListener("statechange", onState);
      output.removeEventListener("statechange", onState);
      signal.removeEventListener("abort", onAbort);
      if (error) reject(error);
      else resolve(data);
    }
    function onAbort() { finish(signal.reason); }
    function onState() {
      if (input.state === "disconnected" || output.state === "disconnected") {
        finish(new Error("The USB MIDI interface was disconnected."));
      }
    }
    function onMessage({ data }) {
      if (matches(data)) finish(null, Uint8Array.from(data));
    }
    const timer = setTimeout(() => finish(new DOMException("The VL-70m did not return a complete reply.", "TimeoutError")), 3500);
    input.addEventListener("midimessage", onMessage);
    input.addEventListener("statechange", onState);
    output.addEventListener("statechange", onState);
    signal.addEventListener("abort", onAbort, { once: true });
    try {
      output.send(request);
    } catch (error) {
      finish(error);
    }
  });
}

async function retryTimeout(action) {
  try { return await action(); }
  catch (error) {
    if (error.name !== "TimeoutError") throw error;
    return action();
  }
}

async function recoverAndean({ device, tx, bulk, output, select, signal }) {
  const read = (offset, expected) => tx([0xf0, 0x43, 0x30 | device, 0x57, 0x20, 4, offset, 0xf7],
    (data) => data.length === expected.length + 8 && data[0] === 0xf0 && data[1] === 0x43 &&
      data[2] === (0x10 | device) && data[3] === 0x57 && data[4] === 0x20 &&
      data[5] === 4 && data[6] === offset && data.at(-1) === 0xf7 &&
      expected.every((byte, i) => data[7 + i] === byte));

  await read(0x30, [0x6e]);
  await read(0x31, [1, 0]);
  try {
    // Yamaha's Element setter clamps these writable fields to 00 and 01.
    // Edit the working copy only, then recall the ROM preset in finally.
    output.send([0xf0, 0x43, 0x10 | device, 0x57, 0x20, 4, 0x30, 0x6e, 0xf7]);
    await wait(160, signal);
    output.send([0xf0, 0x43, 0x10 | device, 0x57, 0x20, 4, 0x31, 1, 0, 0xf7]);
    await wait(160, signal);
    const frame = await retryTimeout(() => bulk(ELEMENT));
    if (await sha256hex(frame.subarray(9, -2)) !== ANDEAN_NORMALIZED) {
      throw new Error("Andean differs from the verified stock voice. A raw serial capture or ROM dump is required for this version.");
    }
    frame[9 + 0x230] = 0xee;
    frame[9 + 0x232] = 0x80;
    frame[frame.length - 2] = yamahaChecksum(frame.subarray(4, -2));
    return frame;
  } finally {
    try { select(ANDEAN.bank, ANDEAN.program); } catch { /* The port may have closed. */ }
  }
}

export async function captureVl70m({ input, output, channel, device, signal, progress }) {
  await Promise.all([input.open(), output.open()]);
  const tx = (request, matches) => exchange(input, output, request, matches, signal);
  const bulk = (index, accepts = () => true) => {
    const block = layout[index];
    return tx([0xf0, 0x43, 0x20 | device, 0x57, ...block.address, 0xf7],
      (data) => isBulkReply(data, device, block) && !data.subarray(1, -1).some((byte) => byte > 127) && accepts(data));
  };
  const select = (bank, program) => {
    if (output.state === "disconnected") return;
    output.send([0xb0 | channel, 0, 33, 0xb0 | channel, 32, bank, 0xc0 | channel, program]);
  };

  await retryTimeout(() => tx([0xf0, 0x7e, device, 6, 1, 0xf7],
    (data) => data.length === 15 && [0xf0, 0x7e, device, 6, 2, 0x43, 0, 0x41, 0x0c, 2]
      .every((byte, i) => data[i] === byte) && data.at(-1) === 0xf7));
  const initial = await retryTimeout(() => bulk(PART));
  const capture = new Uint8Array(CAPTURE_BYTES);
  let offset = 0;
  let repaired = false;
  try {
    for (let slot = 0; slot < PRESET_COUNT; slot++) {
      const bank = slot >> 7;
      const program = slot & 127;
      signal.throwIfAborted();
      progress(slot, bank, program);
      select(bank, program);
      await wait(150, signal);

      const frames = [];
      try {
        for (const index of REQUEST_ORDER) {
          const matchesPreset = (frame) => index !== PART ||
            (frame[10] === 33 && frame[11] === bank && frame[12] === program);
          try {
            frames[index] = await retryTimeout(() => bulk(index, matchesPreset));
          } catch (error) {
            if (error.name !== "TimeoutError" || index !== ELEMENT || bank !== ANDEAN.bank || program !== ANDEAN.program ||
                String.fromCharCode(...frames[HEADER].subarray(9, 17)) !== ANDEAN.name) throw error;
            progress(slot, bank, program, true);
            frames[index] = await recoverAndean({ device, tx, bulk, output, select, signal });
            repaired = true;
          }
        }
      } catch (error) {
        if (signal.aborted) throw error;
        throw new Error(`Preset ${bank + 1}:${program + 1}. ${error.message}`);
      }
      for (const frame of frames) {
        capture.set(frame, offset);
        offset += frame.length;
      }
    }
    return { capture, repaired };
  } finally {
    if (initial[10] === 33 && initial[11] < 4 && output.state !== "disconnected") {
      try { select(initial[11], initial[12]); } catch { /* The port may have closed. */ }
    }
  }
}

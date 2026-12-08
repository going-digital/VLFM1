import layout from "./midi-bank-layout.json" with { type: "json" };
import { VOICE_BYTES } from "./rom-patches.js";

const PRESET_COUNT = 256;
const FRAME_OVERHEAD = 11;
export const CAPTURE_BYTES = PRESET_COUNT * layout.reduce((sum, block) => sum + FRAME_OVERHEAD + block.size, 0);

function yamahaChecksum(bytes) {
  return -bytes.reduce((sum, byte) => sum + byte, 0) & 127;
}

export function isBulkReply(block, device, { address, size }) {
  return block.length === size + FRAME_OVERHEAD &&
    block[0] === 0xf0 && block[1] === 0x43 && device < 16 && block[2] === device &&
    block[3] === 0x57 && block[4] === (size >> 7) && block[5] === (size & 127) &&
    address.every((byte, i) => block[6 + i] === byte) && block.at(-1) === 0xf7 &&
    block.at(-2) < 128 && yamahaChecksum(block.subarray(4, -1)) === 0;
}

export function readMidiBank(bytes, tables) {
  if (bytes.length !== CAPTURE_BYTES) {
    throw new Error("Expected a complete MIDI voice set containing both VL-70m preset banks.");
  }
  const voices = [];
  let at = 0;
  const device = bytes[2];
  // These maps are the H8 preset unpacker's inverses. The MIDI part block
  // carries extra working parameters that do not belong in a ROM record.
  const map = {
    header: tables.subarray(137, 152),
    part: tables.subarray(152, 202),
    effects: tables.subarray(202, 300),
  };
  for (let slot = 0; slot < PRESET_COUNT; slot++) {
    const bank = slot >> 7;
    const program = slot & 127;
    const sections = {
      header: new Uint8Array(15), part: new Uint8Array(108), effects: new Uint8Array(104), element: null,
    };
    for (const { address, size, section, offset } of layout) {
      const end = at + size + FRAME_OVERHEAD;
      const block = bytes.subarray(at, end);
      at = end;
      if (!isBulkReply(block, device, { address, size })) {
        throw new Error(`Invalid dump block at Preset ${bank + 1}:${program + 1}.`);
      }
      // Read by length to support original captures from a raw serial bridge.
      const payload = block.subarray(9, -2);
      if (section === "element") sections.element = payload;
      else if (section) sections[section].set(payload, offset);
    }
    if (sections.part[1] !== 33 || sections.part[2] !== bank || sections.part[3] !== program) {
      throw new Error(`The MIDI capture is missing Preset ${bank + 1}:${program + 1} or has it out of order.`);
    }
    const record = new Uint8Array(VOICE_BYTES);
    let offset = 0;
    for (const [section, offsets] of Object.entries(map)) {
      for (const address of offsets) record[offset++] = sections[section][address];
    }
    record.set(sections.element, offset);
    voices.push(record);
  }
  return voices;
}

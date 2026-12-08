import { readFirmware } from "./firmware.js";
import { checkPresets, decodeBank, loadCodec, loadVoices, packBank } from "./rom-patches.js";
import { BANK_CAPACITY, makePackage, unpackTemplate } from "./rom-package.js";

export async function buildFromRom({ template, rom, windlist, wasm }, progress = () => {}) {
  // Verify the trusted firmware in the same code path as an existing .fwsc.
  const base = await readFirmware(template);
  if (rom.size !== 1024 * 1024) throw new Error("Choose a raw 1 MiB VL-70m ROM dump.");
  if (windlist.size !== 0xc00 + 37 * 0x60e) throw new Error("Choose the original 37-voice BEST-OF.LIB.");
  const [romBytes, windlistBytes] = await Promise.all([rom.arrayBuffer(), windlist.arrayBuffer()]);
  const { voices, order, curves } = await loadVoices(new Uint8Array(romBytes), new Uint8Array(windlistBytes));
  const layout = unpackTemplate(base.image);
  const codec = await loadCodec(wasm);
  try {
    const originals = decodeBank(layout.bank, curves, codec);
    const warnings = checkPresets(voices, originals);
    const packed = packBank(voices, originals, curves, codec, BANK_CAPACITY, progress);
    const firmware = await makePackage(base, layout, packed);
    return { ...firmware, name: "VLFM1 89351DDE · ROM + Windlist", order, warnings, packedBytes: packed.length };
  } finally {
    codec.close();
  }
}

import { readFirmware } from "./firmware.js";
import { checkPresets, decodeBank, loadCodec, loadVoices, packBank } from "./rom-patches.js";
import { BANK_CAPACITY, makePackage, makeRomOnlyPackage, unpackTemplate } from "./rom-package.js";
import { localAssets } from "./rom-data.js";

export async function buildFromRom({ template, rom, windlist, wasm, scaffold, manifest, pressure }, progress = () => {}) {
  if (rom.size !== 1024 * 1024) throw new Error("Choose a raw 1 MiB VL-70m ROM dump.");
  if (windlist.size !== 0xc00 + 37 * 0x60e) throw new Error("Choose the original 37-voice BEST-OF.LIB.");
  const [romBytes, windlistBytes] = await Promise.all([rom.arrayBuffer(), windlist.arrayBuffer()]);
  const { voices, order, curves, image } = await loadVoices(new Uint8Array(romBytes), new Uint8Array(windlistBytes));
  const codec = await loadCodec(wasm);
  try {
    if (!template) {
      checkPresets(voices);
      const packed = packBank(voices, null, curves, codec, manifest.slots.factory_bank.size, progress);
      const assets = await localAssets(image, curves, packed, pressure);
      const firmware = await makeRomOnlyPackage(scaffold, manifest, assets);
      return { ...firmware, name: "VLFM1 ROM-only · ROM + Windlist", order, warnings: [], packedBytes: packed.length };
    }
    const base = await readFirmware(template);
    const layout = unpackTemplate(base.image);
    const originals = decodeBank(layout.bank, curves, codec);
    const warnings = checkPresets(voices, originals);
    const packed = packBank(voices, originals, curves, codec, BANK_CAPACITY, progress);
    const firmware = await makePackage(base, layout, packed);
    return { ...firmware, name: "VLFM1 89351DDE · ROM + Windlist", order, warnings, packedBytes: packed.length };
  } finally {
    codec.close();
  }
}

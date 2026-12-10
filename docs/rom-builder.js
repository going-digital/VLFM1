import { readFirmware } from "./firmware.js";
import { checkPresets, curveLayout, decodeBank, loadCodec, loadVoices, loadWindlist, packBank, readRomBanks, VOICE_BYTES, VOICE_COUNT } from "./rom-patches.js";
import { BANK_CAPACITY, makePackage, makeRomOnlyPackage, unpackTemplate } from "./rom-package.js";
import { localAssets } from "./rom-data.js";
import { appendRomDemos, readRomDemos } from "./rom-demos.js";
import { packInternal } from "./rom-internal.js";
import { CAPTURE_BYTES, readMidiBank } from "./midi-bank.js";

export function isMidiCapture(file) {
  return /\.syx$/i.test(file.name);
}

export async function buildFromRom({ template, rom, windlist, voices: edited, wasm, scaffold, manifest, pressure }, progress = () => {}) {
  const midi = isMidiCapture(rom);
  if (midi) {
    if (!template) throw new Error("A MIDI bank capture needs the full-effects base package 89351DDE.");
    if (rom.size !== CAPTURE_BYTES) throw new Error("Choose a complete MIDI voice set of 256 VL-70m presets.");
  } else if (rom.size !== 1024 * 1024) {
    throw new Error("Choose a raw 1 MiB VL-70m ROM dump.");
  }
  if (edited ? midi || edited.length !== VOICE_COUNT || edited.some(voice => voice.length !== VOICE_BYTES)
    : windlist?.size !== 0xc00 + 37 * 0x60e) {
    throw new Error(edited ? "Use a local ROM and 293 complete native records."
      : "Choose the original 37-voice BEST-OF.LIB.");
  }
  const [source, library, base] = await Promise.all([
    rom.arrayBuffer().then((bytes) => new Uint8Array(bytes)),
    edited ? null : windlist.arrayBuffer().then((bytes) => new Uint8Array(bytes)),
    template ? readFirmware(template) : null,
  ]);
  const layout = base ? unpackTemplate(base.image) : null;
  let input;
  if (edited) {
    const { image, order } = await readRomBanks(source);
    input = { image, order, voices: edited, curves: curveLayout(image.subarray(0xcd070, 0xcd070 + 69 * 12)) };
  } else if (midi) {
    input = {
      voices: [...readMidiBank(source, layout.presetTables), ...await loadWindlist(library)],
      order: "raw MIDI capture",
      curves: curveLayout(layout.presetTables.subarray(300)),
    };
  } else {
    input = await loadVoices(source, library);
  }
  const { voices, order, curves, image } = input;
  const codec = await loadCodec(wasm);
  try {
    if (!template) {
      checkPresets(voices);
      const demos = readRomDemos(image);
      const internal = packInternal(image, voices);
      const packed = packBank(voices, null, curves, codec,
        manifest.slots.factory_bank.size - demos.size - internal.length, progress);
      const demoAssets = appendRomDemos(packed, demos);
      const bank = new Uint8Array(demoAssets.factory_bank.length + internal.length);
      bank.set(demoAssets.factory_bank);
      bank.set(internal, demoAssets.factory_bank.length);
      const internalOffset = new DataView(new ArrayBuffer(4));
      internalOffset.setUint32(0, demoAssets.factory_bank.length, true);
      const assets = await localAssets(image, curves, packed.length, pressure);
      const firmware = await makeRomOnlyPackage(scaffold, manifest, { ...assets, ...demoAssets,
        factory_bank: bank, factory_internal_offset: new Uint8Array(internalOffset.buffer) });
      return { ...firmware, name: "VLFM1 ROM-only · ROM + Windlist", order, warnings: [],
        packedBytes: packed.length, demoCount: demos.demos.length };
    }
    const originals = decodeBank(layout.bank, curves, codec);
    const warnings = checkPresets(voices, originals);
    const packed = packBank(voices, originals, curves, codec, BANK_CAPACITY, progress);
    const firmware = await makePackage(base, layout, packed);
    const sourceName = midi ? "MIDI" : "ROM";
    return { ...firmware, name: `VLFM1 89351DDE · ${sourceName} + Windlist`, order, warnings, packedBytes: packed.length };
  } finally {
    codec.close();
  }
}

// Package offsets for the SHA-256-pinned full-effects builds. The PI32
// immediate operands supply the byte size of the compressed bank.
import { checkUfw, productOf, sha256hex, ufwEntries } from "./vendor/fm1-base/fm1pkg.js";

const fullEffectsLayouts = {
  "89351DDE": { appEnd: 0xb8000, capacity: 233756, bankOffset: 0x332f4, presetTableOffset: 0x70610,
    sizeImmediates: [0xb1dc, 0xd36a] },
  "5A6D39DD": { appEnd: 0xba000, capacity: 233756, bankOffset: 0x36d64, presetTableOffset: 0x74e14,
    sizeImmediates: [0xb500] },
};
const FLASH_APP = 0x4000;
const SFC_KEY = 0x980f;

function crc16(bytes) {
  let crc = 0;
  for (const byte of bytes) {
    crc ^= byte << 8;
    for (let i = 0; i < 8; i++) crc = ((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0)) & 0xffff;
  }
  return crc;
}

function crypt(bytes, key) {
  for (let i = 0; i < bytes.length; i++) {
    bytes[i] ^= key & 255;
    key = ((key << 1) ^ ((key & 0x8000) ? 0x1021 : 0)) & 0xffff;
  }
}

function sfc(area) {
  for (let i = 0; i < area.length; i += 32) crypt(area.subarray(i, i + 32), SFC_KEY ^ (i >> 2));
}

function flashLayout(logicalImage, flashEnd) {
  const { 0: part } = ufwEntries(logicalImage);
  if (!part || part.len !== flashEnd) throw new Error("Unexpected application flash size.");
  const flash = logicalImage.slice(part.off, part.off + part.len);
  const area = flash.subarray(FLASH_APP);
  sfc(area);
  const view = new DataView(area.buffer, area.byteOffset, area.byteLength);
  const size = view.getUint32(8, true);
  const app = view.getUint32(0x24, true);
  const room = view.getUint32(0x28, true);
  if (app !== 0x120 || size > area.length || size < app + room) throw new Error("Unexpected application layout.");
  if (view.getUint16(0, true) !== crc16(area.subarray(2, 32)) ||
      view.getUint16(2, true) !== crc16(area.subarray(32, size)) ||
      view.getUint16(0x20, true) !== crc16(area.subarray(0x22, 0x40)) ||
      view.getUint16(0x22, true) !== crc16(area.subarray(app, app + room))) {
    throw new Error("The template application failed its flash checksums.");
  }
  return { part, flash, area, view, size, app, room };
}

export function unpackTemplate(base) {
  const spec = fullEffectsLayouts[base.id];
  if (!spec) throw new Error("Unsupported full-effects layout.");
  const { capacity, bankOffset, presetTableOffset, sizeImmediates } = spec;
  const layout = flashLayout(base.image, spec.appEnd);
  if (bankOffset + capacity > layout.app + layout.room ||
      presetTableOffset + 1128 > layout.app + layout.room ||
      sizeImmediates.some((offset, i) => layout.view.getUint16(offset - 2, true) !== (0xffc0 + i) ||
        layout.view.getUint32(offset, true) !== capacity)) {
    throw new Error(`Unexpected application layout for build ${base.id}.`);
  }
  return {
    ...layout,
    capacity, sizeImmediates,
    bank: layout.area.subarray(bankOffset, bankOffset + capacity),
    presetTables: layout.area.subarray(presetTableOffset, presetTableOffset + 1128),
  };
}

function updateUfw(image, template) {
  // The pinned template puts flash in UFW entry 0 and the unchanged loader in entry 1.
  const header = image.subarray(0, 0x40);
  const flashEntry = image.subarray(0x40, 0x90);
  const table = image.subarray(0x40, 0xe0);
  crypt(flashEntry, 0xffff);
  new DataView(flashEntry.buffer, flashEntry.byteOffset, flashEntry.byteLength)
    .setUint16(4, crc16(template.flash), true);
  crypt(flashEntry, 0xffff);
  crypt(header, 0xffff);
  const view = new DataView(header.buffer, header.byteOffset, header.length);
  view.setUint16(2, crc16(table), true);
  view.setUint16(0, crc16(header.subarray(2)), true);
  crypt(header, 0xffff);
  return image;
}

export async function makePackage(base, template, bank) {
  if (bank.length > template.capacity) throw new Error("The new preset bank exceeds this template's capacity.");
  template.bank.fill(0xff);
  template.bank.set(bank);
  const { view } = template;
  for (const offset of template.sizeImmediates) view.setUint32(offset, bank.length, true);
  return sealPackage(base.image, template, base.product);
}

export async function makeRomOnlyPackage(image, manifest, assets) {
  if (await sha256hex(image) !== manifest.templateSha256 || manifest.product !== "FM-1_000") {
    throw new Error("Unexpected VLFM1 ROM-only scaffold.");
  }
  checkUfw(image);
  const template = flashLayout(image, manifest.appEnd);
  if (Object.keys(manifest.slots).length !== Object.keys(assets).length) {
    throw new Error("The scaffold asset layout is incomplete.");
  }
  for (const [name, bytes] of Object.entries(assets)) {
    const slot = manifest.slots[name];
    if (!slot || slot.offset < template.app || slot.offset + slot.size > template.app + template.room ||
        (name === "factory_bank" ? bytes.length > slot.size : bytes.length !== slot.size)) {
      throw new Error(`Unexpected storage for ${name} in the ROM-only scaffold.`);
    }
    const region = template.area.subarray(slot.offset, slot.offset + slot.size);
    if (region.some((byte) => byte !== 0)) throw new Error(`The ${name} slot is not empty.`);
    region.set(bytes);
  }
  return sealPackage(image, template, manifest.product);
}

async function sealPackage(logical, template, product) {
  const { view, area, size, app, room } = template;
  view.setUint16(0x22, crc16(area.subarray(app, app + room)), true);
  view.setUint16(0x20, crc16(area.subarray(0x22, 0x40)), true);
  view.setUint16(2, crc16(area.subarray(32, size)), true);
  view.setUint16(0, crc16(area.subarray(2, 32)), true);
  sfc(area);

  const image = logical.slice();
  image.set(template.flash, template.part.off);
  updateUfw(image, template);
  checkUfw(image);

  const bytes = new Uint8Array(image.length + 20);
  for (let i = 0; i < 20; i++) {
    bytes.set(image.subarray(47 * i, 47 * (i + 1)), 48 * i);
    bytes[48 * i + 47] = i < product.length ? (product.charCodeAt(i) + i + 1) & 255 : 0x7d;
  }
  bytes.set(image.subarray(20 * 47), 20 * 48);
  if (productOf(bytes) !== product) throw new Error("The converted package identity changed.");
  const hash = await sha256hex(bytes);
  return { bytes: bytes.buffer, image, product, hash };
}

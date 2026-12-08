// Package offsets for the SHA-256-pinned build 89351DDE. The bank is stored
// within the app slot, and the two PI32 immediate operands are its byte size.
import { checkUfw, productOf, sha256hex, ufwEntries } from "./vendor/fm1-base/fm1pkg.js";

export const BANK_CAPACITY = 233756;
const BANK_OFFSET = 0x332f4;
const SIZE_IMMEDIATES = [0xb1dc, 0xd36a];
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

export function unpackTemplate(logicalImage) {
  const { 0: part } = ufwEntries(logicalImage);
  if (!part || part.len !== 0xb8000) throw new Error("Unexpected flash size for build 89351DDE.");
  const flash = logicalImage.slice(part.off, part.off + part.len);
  const area = flash.subarray(FLASH_APP);
  sfc(area);
  const view = new DataView(area.buffer, area.byteOffset, area.byteLength);
  const size = view.getUint32(8, true);
  const app = view.getUint32(0x24, true);
  const room = view.getUint32(0x28, true);
  if (app !== 0x120 || size > area.length || size < app + room || BANK_OFFSET + BANK_CAPACITY > app + room ||
      SIZE_IMMEDIATES.some((offset, i) => view.getUint16(offset - 2, true) !== (0xffc0 + i) ||
        view.getUint32(offset, true) !== BANK_CAPACITY)) {
    throw new Error("Unexpected application layout for build 89351DDE.");
  }
  if (view.getUint16(0, true) !== crc16(area.subarray(2, 32)) ||
      view.getUint16(2, true) !== crc16(area.subarray(32, size)) ||
      view.getUint16(0x20, true) !== crc16(area.subarray(0x22, 0x40)) ||
      view.getUint16(0x22, true) !== crc16(area.subarray(app, app + room))) {
    throw new Error("The template application failed its flash checksums.");
  }
  return { part, flash, area, view, size, app, room, bank: area.subarray(BANK_OFFSET, BANK_OFFSET + BANK_CAPACITY) };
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
  if (bank.length > BANK_CAPACITY) throw new Error("The new preset bank exceeds this template's capacity.");
  template.bank.fill(0xff);
  template.bank.set(bank);
  const { view, area, size, app, room } = template;
  for (const offset of SIZE_IMMEDIATES) view.setUint32(offset, bank.length, true);
  view.setUint16(0x22, crc16(area.subarray(app, app + room)), true);
  view.setUint16(0x20, crc16(area.subarray(0x22, 0x40)), true);
  view.setUint16(2, crc16(area.subarray(32, size)), true);
  view.setUint16(0, crc16(area.subarray(2, 32)), true);
  sfc(area);

  const image = base.image.slice();
  image.set(template.flash, template.part.off);
  updateUfw(image, template);
  checkUfw(image);

  // Preserve the product markers from the verified template.
  const bytes = new Uint8Array(base.bytes.slice(0));
  for (let i = 0; i < 20; i++) bytes.set(image.subarray(47 * i, 47 * (i + 1)), 48 * i);
  bytes.set(image.subarray(20 * 47), 20 * 48);
  const product = productOf(bytes);
  if (product !== base.product) throw new Error("The converted package identity changed.");
  const hash = await sha256hex(bytes);
  return { bytes: bytes.buffer, image, product, hash };
}

import { hasLoader } from "./vendor/fm1-base/fm1ota.js";
import { checkUfw, logicalImage, productOf, sha256hex, ufwEntries } from "./vendor/fm1-base/fm1pkg.js";

// Pin complete package bytes. FM-1_000 is shared with other FM-1 firmware.
const builds = new Map([
  ["9e1aadcd17fe4507c1ac0d0c36af1a1d812a99593bccd1ebc477b656bfb8da65",
    "VLFM1 89351DDE · Stock + Windlist"],
]);

export async function readFirmware(file) {
  if (file.size > 1024 * 1024) throw new Error("This file is too large for a VLFM1 package.");
  const bytes = await file.arrayBuffer();
  const hash = await sha256hex(bytes);
  const name = builds.get(hash);
  if (!name) throw new Error("Choose an approved VLFM1 package. This site currently supports build 89351DDE.");

  const packageBytes = new Uint8Array(bytes);
  const product = productOf(packageBytes);
  const image = logicalImage(packageBytes);
  checkUfw(image);
  const parts = ufwEntries(image);
  if (product !== "FM-1_000" || !parts[0]?.len || !parts[100]?.len || !hasLoader(image)) {
    throw new Error("The package must contain the FM-1 application and its Felucca update loader.");
  }
  return { name, bytes, product, image, hash };
}

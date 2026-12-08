import { buildFromRom, isMidiCapture } from "./rom-builder.js";

self.onmessage = build;

async function asset(path) {
  const response = await fetch(new URL(path, import.meta.url));
  if (!response.ok) throw new Error(`A browser build asset did not load (HTTP ${response.status}).`);
  return response;
}

async function romOnlyAssets() {
  const [manifest, scaffold, pressure] = await Promise.all([
    asset("./rom-only/layout.json").then((response) => response.json()),
    asset("./rom-only/template.dat").then((response) => response.arrayBuffer()),
    asset("./rom-only/pressure.wasm").then((response) => response.arrayBuffer()),
  ]);
  return { manifest, scaffold: new Uint8Array(scaffold), pressure };
}

async function build({ data }) {
  try {
    const [wasm, extra] = await Promise.all([
      asset("./vendor/salvador/salvador.wasm").then((response) => response.arrayBuffer()),
      data.template || isMidiCapture(data.rom) ? null : romOnlyAssets(),
    ]);
    const firmware = await buildFromRom({ ...data, ...extra, wasm },
      (count, total) => self.postMessage({ count, total }));
    self.postMessage({ firmware }, [firmware.bytes, firmware.image.buffer]);
  } catch (error) {
    self.postMessage({ error: error.message });
  }
}

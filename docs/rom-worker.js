import { buildFromRom } from "./rom-builder.js";

self.onmessage = async ({ data }) => {
  try {
    const response = await fetch("./vendor/salvador/salvador.wasm");
    if (!response.ok) throw new Error(`The preset compressor did not load (HTTP ${response.status}).`);
    const firmware = await buildFromRom({ ...data, wasm: await response.arrayBuffer() },
      (count, total) => self.postMessage({ count, total }));
    self.postMessage({ firmware }, [firmware.bytes, firmware.image.buffer]);
  } catch (error) {
    self.postMessage({ error: error.message });
  }
};

import { captureVl70m } from "./midi-capture.js";
import { livePorts } from "./vendor/fm1-base/fm1ports.js";
import { customBlock, readCustomDump } from "./voice-files.js";

const get = (id) => document.getElementById(id);
const connect = get("capture-connect");
const start = get("capture-start");
const custom = get("capture-custom");
const cancel = get("capture-cancel");
const input = get("capture-input");
const output = get("capture-output");
const channel = get("capture-channel");
const device = get("capture-device");
const settings = get("capture-settings");
const progress = get("capture-progress");
const status = get("capture-status");
const error = get("capture-error");
const download = get("capture-download");
const library = get("capture-library");
let midi, session, downloadUrl;

function fillPorts(select, ports, placeholder) {
  const previous = select.value;
  select.replaceChildren(new Option(placeholder, ""), ...ports.map((port) => new Option(port.name || port.id, port.id)));
  select.value = ports.some(({ id }) => id === previous) ? previous : ports.length === 1 ? ports[0].id : "";
}
function refresh() {
  settings.disabled = !midi || !!session;
  start.disabled = !midi || !!session || !input.value || !output.value;
  custom.disabled = !midi || !!session || !input.value;
  cancel.hidden = !session;
  connect.disabled = !navigator.requestMIDIAccess || !!session;
}
function showPorts() {
  if (session) return;
  fillPorts(input, livePorts(midi.inputs), "Select MIDI input");
  fillPorts(output, livePorts(midi.outputs), "Select MIDI output");
  refresh();
}

connect.addEventListener("click", async () => {
  error.textContent = "";
  connect.disabled = true;
  try {
    const access = await navigator.requestMIDIAccess({ sysex: true });
    midi?.removeEventListener("statechange", showPorts);
    midi = access;
    midi.addEventListener("statechange", showPorts);
    settings.hidden = false;
    status.textContent = "Select the interface ports connected to the Yamaha.";
    showPorts();
  } catch (cause) {
    error.textContent = `USB MIDI access failed. ${cause.message}`;
  } finally {
    refresh();
  }
});

for (const field of [input, output]) field.addEventListener("change", refresh);

start.addEventListener("click", async () => {
  const receive = midi?.inputs.get(input.value);
  const send = midi?.outputs.get(output.value);
  if (session || !receive || !send || !channel.reportValidity() || !device.reportValidity()) return;
  session = new AbortController();
  refresh();
  progress.hidden = false;
  progress.value = 0;
  status.textContent = "Checking the VL-70m. Use VOICE mode.";
  error.textContent = "";
  if (downloadUrl) URL.revokeObjectURL(downloadUrl);
  download.hidden = true;
  library.hidden = true;
  try {
    const { capture, andeanNormalized } = await captureVl70m({
      input: receive,
      output: send,
      channel: Number(channel.value) - 1,
      device: Number(device.value) - 1,
      signal: session.signal,
      progress(count, bank, program, normalizing) {
        progress.value = count;
        status.textContent = normalizing
          ? "Normalizing Andean’s unused breakpoint…"
          : `Reading Preset ${bank + 1}:${program + 1} · ${count} of 256 captured`;
      },
    });
    downloadUrl = URL.createObjectURL(new Blob([capture], { type: "application/octet-stream" }));
    download.href = downloadUrl;
    download.download = "VL70m-preset-banks.syx";
    download.hidden = false;
    library.hidden = false;
    progress.value = 256;
    status.textContent = andeanNormalized ? "All 256 presets captured. Andean’s unused breakpoint was normalized."
      : "All 256 presets captured. Save the voice set below.";
  } catch (cause) {
    status.textContent = session.signal.aborted ? "Capture cancelled." : "";
    if (!session.signal.aborted) error.textContent = cause.message;
    progress.hidden = true;
  } finally {
    session = null;
    cancel.disabled = false;
    showPorts();
  }
});

function receiveCustom(port, number, signal) {
  return new Promise((resolve, reject) => {
    const frames = [];
    let pause;
    function finish(error, data) {
      clearTimeout(timeout);
      clearTimeout(pause);
      port.removeEventListener("midimessage", onMidi);
      port.removeEventListener("statechange", onDisconnect);
      signal.removeEventListener("abort", onAbort);
      if (error) reject(error);
      else resolve(data);
    }
    function onAbort() { finish(signal.reason); }
    function onDisconnect() {
      if (port.state === "disconnected") finish(new Error("The Yamaha MIDI input disconnected."));
    }
    function complete() {
      try {
        const data = new Uint8Array(frames.reduce((size, frame) => size + frame.length, 0));
        let offset = 0;
        for (const frame of frames) {
          data.set(frame, offset);
          offset += frame.length;
        }
        const count = readCustomDump(data).length;
        finish(null, { data, count });
      } catch (error) { finish(error); }
    }
    function onMidi({ data }) {
      if (data[0] !== 0xf0 || data[1] !== 0x43 || data[2] !== number || data[3] !== 0x57) return;
      try {
        if (!customBlock(data)) return;
        frames.push(data.slice());
        clearTimeout(pause);
        pause = setTimeout(complete, 1500);
      } catch (error) { finish(error); }
    }
    const timeout = setTimeout(() => finish(new Error("No complete Yamaha Custom dump arrived.")), 45000);
    port.addEventListener("midimessage", onMidi);
    port.addEventListener("statechange", onDisconnect);
    signal.addEventListener("abort", onAbort, { once: true });
  });
}

custom.addEventListener("click", async () => {
  const receive = midi?.inputs.get(input.value);
  if (session || !receive || !device.reportValidity()) return;
  session = new AbortController();
  refresh();
  progress.hidden = true;
  error.textContent = "";
  if (downloadUrl) URL.revokeObjectURL(downloadUrl);
  download.hidden = true;
  library.hidden = true;
  try {
    await receive.open();
    session.signal.throwIfAborted();
    status.textContent = "On the VL-70m, choose UTIL → DUMPOUT → CUSTOM and send C1–C6 or ALL.";
    const { data, count } = await receiveCustom(receive, Number(device.value) - 1, session.signal);
    downloadUrl = URL.createObjectURL(new Blob([data], { type: "application/octet-stream" }));
    download.href = downloadUrl;
    download.download = "VL70m-custom.syx";
    download.hidden = false;
    library.hidden = false;
    status.textContent = `Received ${count} Custom voices.`;
  } catch (cause) {
    status.textContent = session.signal.aborted ? "Capture cancelled." : "";
    if (!session.signal.aborted) error.textContent = cause.message;
  } finally {
    session = null;
    cancel.disabled = false;
    showPorts();
  }
});

cancel.addEventListener("click", () => {
  cancel.disabled = true;
  session?.abort();
});
if (!navigator.requestMIDIAccess) status.textContent = "Use a Web MIDI browser such as Chrome or Edge to capture.";
refresh();

import { captureVl70m } from "./midi-capture.js";
import { livePorts } from "./vendor/fm1-base/fm1ports.js";

const get = (id) => document.getElementById(id);
const connect = get("capture-connect");
const start = get("capture-start");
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
let midi, session, downloadUrl;

function fillPorts(select, ports, placeholder) {
  const previous = select.value;
  select.replaceChildren(new Option(placeholder, ""), ...ports.map((port) => new Option(port.name || port.id, port.id)));
  select.value = ports.some(({ id }) => id === previous) ? previous : ports.length === 1 ? ports[0].id : "";
}
function refresh() {
  settings.disabled = !midi || !!session;
  start.disabled = !midi || !!session || !input.value || !output.value;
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
    download.hidden = false;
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
cancel.addEventListener("click", () => {
  cancel.disabled = true;
  session?.abort();
});
if (!navigator.requestMIDIAccess) status.textContent = "Use a Web MIDI browser such as Chrome or Edge to capture.";
refresh();

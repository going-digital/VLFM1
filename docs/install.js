import { Updater, IS_MVAVE_LOADER, hasLoader } from "./vendor/fm1-base/fm1ota.js";
import { checkUfw, logicalImage, productOf, sha256hex, ufwEntries } from "./vendor/fm1-base/fm1pkg.js";
import { livePorts, pairs } from "./vendor/fm1-base/fm1ports.js";

const get = (id) => document.getElementById(id);
const fileInput = get("package");
const connect = get("connect");
const write = get("write");
const port = get("port");
const progress = get("progress");
const status = get("status");
const error = get("error");
let midi;
let firmware;
let busy = false;
let reading = false;

function usbPairs(access) {
  const nameWithoutNumber = (name) => name.replace(/\s+\d+$/, "");
  const candidates = pairs(access).filter(({ input, output }) =>
    input.name && output.name && nameWithoutNumber(input.name) === nameWithoutNumber(output.name));
  return candidates.filter(({ output }) => candidates.filter((pair) => pair.output.id === output.id).length === 1);
}

function refreshControls() {
  fileInput.disabled = busy || reading;
  connect.disabled = busy || reading || !navigator.requestMIDIAccess;
  port.disabled = busy;
  write.disabled = busy || reading || !firmware || !port.value;
}

function refreshPorts() {
  if (busy) return;
  const previous = port.value;
  const choices = usbPairs(midi);
  port.replaceChildren(new Option("Select the FM-1", ""));
  for (const { name, input } of choices) {
    port.add(new Option(name, input.id));
  }
  port.value = choices.some(({ input }) => input.id === previous) ? previous : choices.length === 1 ? choices[0].input.id : "";
  get("port-picker").hidden = !choices.length;
  if (!choices.length) status.textContent = "No paired USB MIDI ports found. Check the data cable and USB device mode.";
  else if (status.textContent.startsWith("No paired USB MIDI ports")) status.textContent = "";
  refreshControls();
}

fileInput.addEventListener("change", async () => {
  error.textContent = "";
  status.textContent = "";
  get("package-info").textContent = "";
  firmware = null;
  const [file] = fileInput.files;
  if (!file) {
    refreshControls();
    return;
  }

  reading = true;
  refreshControls();
  try {
    const bytes = new Uint8Array(await file.arrayBuffer());
    const product = productOf(bytes);
    if (product !== "FM-1_000") throw new Error("Choose a VLFM1 .fwsc build with package ID FM-1_000.");
    const image = logicalImage(bytes);
    checkUfw(image);
    const parts = ufwEntries(image);
    if (!parts[0]?.len || !parts[100]?.len || !hasLoader(image)) {
      throw new Error("The package must contain an FM-1 application and its Felucca update loader.");
    }
    const hash = await sha256hex(bytes);
    firmware = { name: file.name, product, image, hash };
    get("package-info").textContent = `${file.name} · ${product} · SHA-256 ${hash}`;
  } catch (err) {
    error.textContent = err.message;
  } finally {
    reading = false;
    refreshControls();
  }
});

connect.addEventListener("click", async () => {
  error.textContent = "";
  try {
    const connected = await navigator.requestMIDIAccess({ sysex: true });
    midi?.removeEventListener("statechange", refreshPorts);
    midi = connected;
    midi.addEventListener("statechange", refreshPorts);
    status.textContent = "";
    refreshPorts();
  } catch (err) {
    error.textContent = `USB MIDI access failed. Allow MIDI and SysEx access in your browser. ${err.message}`;
  }
});

port.addEventListener("change", refreshControls);

// The selected input and output are the only ports offered to Updater. When
// the hardware re-enumerates, accept one new matching pair, excluding all
// other MIDI ports that were already present when the update began.
function restrictAccess(access, selected) {
  const otherInputs = new Set(livePorts(access.inputs).map(({ id }) => id).filter((id) => id !== selected.input.id));
  const otherOutputs = new Set(livePorts(access.outputs).map(({ id }) => id).filter((id) => id !== selected.output.id));
  const choose = () => {
    const candidates = usbPairs(access);
    const original = candidates.find(({ input, output }) => input.id === selected.input.id && output.id === selected.output.id);
    if (original) return original;
    const arrivals = candidates.filter(({ input, output }) =>
      !otherInputs.has(input.id) && !otherOutputs.has(output.id));
    return arrivals.length === 1 ? arrivals[0] : null;
  };
  return {
    get inputs() {
      const pair = choose();
      return new Map(pair ? [[pair.input.id, pair.input]] : []);
    },
    get outputs() {
      const pair = choose();
      return new Map(pair ? [[pair.output.id, pair.output]] : []);
    },
  };
}

function reportStep(step, detail, bytes) {
  const messages = {
    start: "Checking the connected FM-1…",
    verify: "The FM-1 is checking the package…",
    loader: "Waiting for the update loader…",
    mode: "The update loader is ready…",
    write: "Writing firmware. Keep the USB cable connected.",
    reboot: "Waiting for the FM-1 to restart…",
    done: "Firmware installed. The FM-1 has restarted.",
  };
  if (messages[step] && status.textContent !== messages[step]) status.textContent = messages[step];
  if (step === "write") {
    progress.max = firmware.image.length;
    progress.value = Math.min(bytes, progress.max - 1);
  }
  if (step === "done") progress.value = progress.max;
}

write.addEventListener("click", async () => {
  const selected = usbPairs(midi).find(({ input }) => input.id === port.value);
  if (!selected || !firmware) return;

  error.textContent = "";
  busy = true;
  refreshControls();
  const updater = new Updater(restrictAccess(midi, selected));
  updater.classic = true;
  try {
    status.textContent = "Reading the FM-1 identity…";
    const device = await updater.probe(selected.name);
    if (!device) throw new Error("That port did not identify itself as an FM-1.");
    if (device.open || IS_MVAVE_LOADER(device)) {
      throw new Error("Use M-VAVE’s recovery installer to return the FM-1 to stock before installing VLFM1.");
    }
    const resuming = /^ota-/i.test(device.model);
    if (!resuming && device.model !== "FM-1") throw new Error(`This device reports ${device.text}.`);
    const action = resuming ? "Resume the interrupted update using the same package" : "Install";
    if (!window.confirm(`${action}?\n\n${firmware.name}\nDevice ${device.text} on ${selected.name}`)) {
      status.textContent = "Update cancelled.";
      return;
    }

    progress.hidden = false;
    progress.removeAttribute("value");
    if (resuming) {
      if (!await updater.resume(firmware.image, reportStep, firmware.product)) {
        throw new Error("The loader did not complete the update. Reconnect and select the same package to resume.");
      }
    } else {
      await updater.install(firmware.image, firmware.product, reportStep, firmware.hash);
    }
  } catch (err) {
    status.textContent = "";
    error.textContent = err.message;
    progress.hidden = true;
  } finally {
    busy = false;
    refreshPorts();
  }
});

if (!navigator.requestMIDIAccess) {
  status.textContent = "Use Chrome or Edge over HTTPS or localhost to install through Web MIDI.";
}
refreshControls();

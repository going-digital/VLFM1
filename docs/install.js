import { Updater, IS_MVAVE_LOADER } from "./vendor/fm1-base/fm1ota.js";
import { livePorts, pairs } from "./vendor/fm1-base/fm1ports.js";
import { readFirmware } from "./firmware.js";
import { setFirmware } from "./emulator.js";

const get = (id) => document.getElementById(id);
const fileInput = get("package");
const connect = get("connect");
const write = get("write");
const port = get("port");
const progress = get("progress");
const status = get("status");
const error = get("error");
const packageError = get("package-error");
const romInput = get("rom");
const windlistInput = get("windlist");
const build = get("build-rom");
const useBase = get("use-base");
const clearBase = get("clear-base");
const romProgress = get("rom-progress");
const romStatus = get("rom-status");
const romError = get("rom-error");
const download = get("download-firmware");
const effectWarnings = get("effect-warnings");
let midi;
let firmware;
let base;
let downloadUrl;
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
  get("rom-fields").disabled = busy || reading;
  build.disabled = busy || reading || !romInput.files.length || !windlistInput.files.length || (fileInput.files.length > 0 && !base);
  useBase.hidden = !base || !(romInput.files.length || windlistInput.files.length);
  clearBase.hidden = !fileInput.files.length;
  clearBase.disabled = busy || reading;
  connect.disabled = busy || reading || !firmware || !navigator.requestMIDIAccess;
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

function useFirmware(next) {
  firmware = next;
  setFirmware(next);
  status.textContent = "";
  error.textContent = "";
  progress.hidden = true;
  get("package-info").textContent = next ? `${next.name} · SHA-256 ${next.hash}` : "";
  refreshControls();
}

function resetBuild() {
  if (downloadUrl) URL.revokeObjectURL(downloadUrl);
  downloadUrl = null;
  download.hidden = true;
  download.removeAttribute("href");
  effectWarnings.hidden = true;
  get("effect-list").replaceChildren();
  romStatus.textContent = "";
  romError.textContent = "";
  romProgress.hidden = true;
  useFirmware(romInput.files.length || windlistInput.files.length ? null : base);
}

fileInput.addEventListener("change", async () => {
  packageError.textContent = "";
  base = null;
  resetBuild();
  const [file] = fileInput.files;
  if (!file) return;

  reading = true;
  refreshControls();
  try {
    base = await readFirmware(file);
    if (romInput.files.length || windlistInput.files.length) {
      get("package-info").textContent = `Base package ${base.id} verified.`;
    } else {
      useFirmware(base);
    }
  } catch (err) {
    packageError.textContent = err.message;
  } finally {
    reading = false;
    refreshControls();
  }
});

function selectBuildInputs() {
  resetBuild();
  if (base && !firmware) get("package-info").textContent = `Base package ${base.id} verified.`;
}
romInput.addEventListener("change", selectBuildInputs);
windlistInput.addEventListener("change", selectBuildInputs);
useBase.addEventListener("click", () => {
  romInput.value = "";
  windlistInput.value = "";
  resetBuild();
});
clearBase.addEventListener("click", () => {
  fileInput.value = "";
  base = null;
  packageError.textContent = "";
  resetBuild();
});

async function buildFirmware(inputs) {
  if (busy || reading) return false;
  resetBuild();
  reading = true;
  refreshControls();
  romStatus.textContent = "Checking the preset source and Windlist files…";
  let worker;
  try {
    worker = new Worker(new URL("./rom-worker.js", import.meta.url), { type: "module" });
    const result = await new Promise((resolve, reject) => {
      worker.onmessage = ({ data }) => {
        if (data.error) reject(new Error(data.error));
        else if (data.firmware) resolve(data.firmware);
        else {
          romProgress.hidden = false;
          romProgress.value = data.count;
          romStatus.textContent = `Packed ${data.count} of ${data.total} presets…`;
        }
      };
      worker.onerror = () => reject(new Error("The browser ROM builder could not start."));
      worker.postMessage({ template: fileInput.files[0], ...inputs });
    });
    downloadUrl = URL.createObjectURL(new Blob([result.bytes], { type: "application/octet-stream" }));
    download.href = downloadUrl;
    const source = inputs.voices ? "Edited" : result.order === "raw MIDI capture" ? "MIDI" : "ROM";
    download.download = `VLFM1-${source}-Windlist-${result.hash.slice(0, 8)}.fwsc`;
    download.hidden = false;
    if (result.warnings.length) {
      for (const warning of result.warnings) {
        const entry = document.createElement("li");
        entry.textContent = warning;
        get("effect-list").append(entry);
      }
      effectWarnings.hidden = false;
    }
    const profile = base ? "Full-effects" : "ROM-only";
    const demos = result.demoCount ? ` Includes ${result.demoCount} onboard demos.` : "";
    romStatus.textContent = `${profile} build ready. Verified 256 presets and 37 Windlist voices (${result.order}).${demos}`;
    useFirmware(result);
    return true;
  } catch (error) {
    romStatus.textContent = "";
    romError.textContent = error.message;
  } finally {
    worker?.terminate();
    romProgress.hidden = true;
    reading = false;
    refreshControls();
  }
}

build.addEventListener("click", () => {
  if (!build.disabled) buildFirmware({ rom: romInput.files[0], windlist: windlistInput.files[0] });
});

export async function buildEditedVoices(rom, voices) {
  const ready = await buildFirmware({ rom, voices });
  if (!ready) throw new Error(romError.textContent || "The installer is busy.");
  document.getElementById("build").scrollIntoView({ block: "start" });
}

connect.addEventListener("click", async () => {
  if (connect.disabled) return;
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
  if (!midi || busy || reading || !firmware) return;
  const selected = usbPairs(midi).find(({ input }) => input.id === port.value);
  if (!selected) return;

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
    const effects = firmware.warnings?.length ? `\n${firmware.warnings.length} presets use effect settings without a reference in the base package.` : "";
    if (!window.confirm(`${action}?\n\n${firmware.name}${effects}\nDevice ${device.text} on ${selected.name}`)) {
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

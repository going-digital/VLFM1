import { buildEditedVoices } from "./install.js";
import { readRomBanks, replaceRomBanks, ROM_VOICES, VOICE_BYTES, WINDLIST_VOICES } from "./rom-patches.js";
import { COMMON_BYTES, presetMaps, readVoiceFile, saveCustomSysex, saveVoiceFile, voiceName } from "./voice-files.js";
import { readFm1Voice } from "./voice-midi.js";
import { livePorts } from "./vendor/fm1-base/fm1ports.js";

const get = id => document.getElementById(id);
const sourceBank = get("voice-source-bank");
const sourceSlot = get("voice-source-slot");
const targetBank = get("voice-target-bank");
const targetSlot = get("voice-target-slot");
const midiIn = get("voice-midi-in");
const midiOut = get("voice-midi-out");
const midiBank = get("voice-midi-bank");
const midiProgram = get("voice-midi-program");
const modelFrame = get("voice-model-frame");

const targetNames = ["Preset 1", "Preset 2", "Bank 3"];
const targets = targetNames.map(name => ({ name, voices: [] }));
const libraries = [...targets];
let base, access, read, modelPort, modelEditing;
let modelRevision = 0;
let busy = false;
let targetFoldersChanged = false;

const selectedBank = () => libraries[Number(sourceBank.value)];
const selectedVoice = () => selectedBank()?.voices[Number(sourceSlot.value)];
const report = message => { get("voice-status").textContent = message; };
const error = cause => { get("voice-error").textContent = cause ? cause.message : ""; };

function options(select, list, preferred = select.value) {
  select.replaceChildren(...list);
  if (list.some(option => option.value === preferred)) select.value = preferred;
  else if (list.length) select.selectedIndex = 0;
}

function slots(voices) {
  return voices.map((voice, i) => new Option(`${String(i + 1).padStart(3, "0")}  ${voiceName(voice)}`, i));
}

function refresh() {
  const voice = selectedVoice();
  const destination = targets[Number(targetBank.value)];
  get("voice-source").disabled = !voice || busy;
  get("voice-destination").disabled = !destination?.voices.length || busy;
  get("voice-copy").disabled = !voice || !destination?.voices.length;
  get("voice-copy-bank").disabled = !voice || !destination?.voices.length ||
    selectedBank().voices.length > destination.voices.length - Number(targetSlot.value);
  get("voice-parameters").hidden = !voice;
  get("voice-model").hidden = !voice;
  get("voice-windlist").hidden = selectedBank()?.voices.length !== WINDLIST_VOICES || selectedBank() === targets[2];
  get("voice-save-rom").disabled = busy || !base;
  get("voice-build").disabled = busy || !base || targets[2].voices.length !== WINDLIST_VOICES;
  midiIn.disabled = !access || !!read;
  midiOut.disabled = !access || !!read;
  midiBank.disabled = !!read;
  midiProgram.disabled = !!read;
  const canRead = access && !read && !busy && midiIn.value && midiOut.value;
  get("voice-midi-read").disabled = !canRead;
  get("voice-midi-bank-read").disabled = !canRead;
  get("voice-midi-cancel").hidden = !read;
  get("voice-midi-connect").disabled = !navigator.requestMIDIAccess || !!read;
}

function refreshSource(preferred) {
  options(sourceBank, libraries.flatMap((bank, i) => bank.voices.length ? [new Option(bank.name, i)] : []), preferred);
  options(sourceSlot, slots(selectedBank()?.voices || []));
  selectVoice();
}

function refreshTarget() {
  options(targetBank, targets.flatMap((bank, i) => bank.voices.length ? [new Option(bank.name, i)] : []));
  options(targetSlot, slots(targets[Number(targetBank.value)]?.voices ?? []));
  refresh();
}

function addLibrary(name, records) {
  libraries.push({ name, voices: records.map(voice => voice.slice()) });
  refreshSource(String(libraries.length - 1));
}

function openRom(file) {
  if (file.size !== (1 << 20)) throw new Error("Choose a raw 1 MiB VL-70m ROM dump.");
  return file.arrayBuffer().then(bytes => readRomBanks(new Uint8Array(bytes)));
}

function download(name, blob) {
  const link = document.createElement("a");
  link.href = URL.createObjectURL(blob);
  link.download = name;
  link.click();
  setTimeout(() => URL.revokeObjectURL(link.href), 1000);
}

async function task(action) {
  if (busy) return;
  error(null);
  busy = true;
  refresh();
  try { await action(); }
  catch (cause) { error(cause); }
  finally { busy = false; refresh(); }
}

get("voice-rom").addEventListener("change", () => {
  const [file] = get("voice-rom").files;
  if (!file) return;
  task(async () => {
    const next = await openRom(file);
    if (targetFoldersChanged && !window.confirm("Replace the two working preset banks with this ROM?")) return;
    base = { ...next, file };
    targets[0].voices = next.voices.slice(0, 128).map(voice => voice.slice());
    targets[1].voices = next.voices.slice(128, ROM_VOICES).map(voice => voice.slice());
    targetFoldersChanged = false;
    refreshSource("0");
    refreshTarget();
    report(`Loaded both banks from ${file.name}.`);
  });
});

get("voice-files").addEventListener("change", () => {
  const files = [...get("voice-files").files];
  get("voice-files").value = "";
  if (!files.length) return;
  task(async () => {
    const imports = [];
    for (const file of files) {
      if (/\.(rom|bin|eprom)$/i.test(file.name)) {
        const { voices } = await openRom(file);
        imports.push([file.name + " · Preset 1", voices.slice(0, 128)], [file.name + " · Preset 2", voices.slice(128)]);
      } else {
        const bank = await readVoiceFile(file, base);
        imports.push([bank.name, bank.records]);
      }
    }
    for (const [name, records] of imports) addLibrary(name, records);
    if (!targets[2].voices.length) {
      const windlist = imports.find(([name, records]) => /^best-of$/i.test(name) && records.length === WINDLIST_VOICES);
      if (windlist) {
        targets[2].voices = windlist[1].map(voice => voice.slice());
        refreshSource("2");
      }
    }
    refreshTarget();
    report(`Added ${imports.reduce((total, [, records]) => total + records.length, 0)} voices to the library.`);
  });
});

get("capture-library").addEventListener("click", () => task(async () => {
  const href = get("capture-download").href;
  if (!href.startsWith("blob:")) throw new Error("Capture the Yamaha preset banks first.");
  const blob = await (await fetch(href)).blob();
  const { records } = await readVoiceFile(new File([blob], get("capture-download").download), base);
  if (records.length === ROM_VOICES) {
    addLibrary("VL-70m MIDI · Preset 1", records.slice(0, 128));
    addLibrary("VL-70m MIDI · Preset 2", records.slice(128));
  } else {
    addLibrary("VL-70m MIDI · Custom", records);
  }
  report(`Added ${records.length} captured Yamaha voices.`);
  get("voices").scrollIntoView({ block: "start" });
}));

sourceBank.addEventListener("change", () => {
  options(sourceSlot, slots(selectedBank().voices), "0");
  selectVoice();
});
sourceSlot.addEventListener("change", selectVoice);
targetBank.addEventListener("change", refreshTarget);
targetSlot.addEventListener("change", refresh);
get("voice-copy").addEventListener("click", () => task(async () => {
  const from = selectedVoice();
  const dest = targets[Number(targetBank.value)];
  const i = Number(targetSlot.value);
  if (!from || !dest?.voices[i]) return;
  if (from.length !== VOICE_BYTES && !window.confirm(
    "This voice has FM-1 Custom extensions. Copy its native Yamaha record into the firmware slot? The extra settings stay in the library voice."
  )) return;
  dest.voices[i] = from.slice(0, VOICE_BYTES);
  targetFoldersChanged = true;
  refreshSource();
  refreshTarget();
  report(`Copied ${voiceName(from)} to ${dest.name}, slot ${i + 1}.`);
}));
get("voice-copy-bank").addEventListener("click", () => task(async () => {
  const source = selectedBank();
  const dest = targets[Number(targetBank.value)];
  const first = Number(targetSlot.value);
  const count = source.voices.length;
  if (!dest || count > dest.voices.length - first) return;
  const extensions = source.voices.some(voice => voice.length !== VOICE_BYTES);
  if (!window.confirm(`Replace ${dest.name} slots ${first + 1}–${first + count} with ${source.name}?` +
    (extensions ? " Only the native Yamaha records go into the firmware bank. Custom extensions stay in the library." : ""))) return;
  dest.voices.splice(first, count, ...source.voices.map(voice => voice.slice(0, VOICE_BYTES)));
  targetFoldersChanged = true;
  refreshSource();
  refreshTarget();
  report(`Copied ${count} voices to ${dest.name}.`);
}));
get("voice-windlist").addEventListener("click", () => task(async () => {
  const voices = selectedBank().voices;
  if (voices.length !== WINDLIST_VOICES) return;
  if (voices.some(voice => voice.length !== VOICE_BYTES)) throw new Error("Copy the native Yamaha portion of extended voices to individual slots.");
  if (targets[2].voices.length && !window.confirm("Replace all 37 Bank 3 slots with this bank?")) return;
  targets[2].voices = voices.map(voice => voice.slice());
  refreshSource();
  refreshTarget();
  report("The selected bank now supplies all 37 Bank 3 slots.");
}));

get("voice-save").addEventListener("click", () => task(async () => {
  const voice = selectedVoice();
  download((voiceName(voice) || "voice").replace(/[^\w -]/g, "_") + ".vlvoice", saveVoiceFile(voiceName(voice), [voice]));
}));
get("voice-save-syx").addEventListener("click", () => task(async () => {
  const voice = selectedVoice();
  download((voiceName(voice) || "voice").replace(/[^\w -]/g, "_") + ".syx", saveCustomSysex(voice));
}));
get("voice-bank-save").addEventListener("click", () => task(async () => {
  const bank = selectedBank();
  download(bank.name.replace(/[^\w -]/g, "_") + ".vlbank", saveVoiceFile(bank.name, bank.voices));
}));
get("voice-save-rom").addEventListener("click", () => task(async () => {
  const image = replaceRomBanks(base, [...targets[0].voices, ...targets[1].voices]);
  download("VL70m-edited.rom", new Blob([image], { type: "application/octet-stream" }));
  report("Saved both edited preset banks in the base ROM’s byte order.");
}));
get("voice-build").addEventListener("click", () => task(async () => {
  await buildEditedVoices(base.file, targets.flatMap(bank => bank.voices));
  report("The edited firmware is ready to download, play or install.");
}));

function refreshMidi() {
  if (!access || read) return;
  const ports = (map, label) => [new Option(label, ""), ...livePorts(map).map(port => new Option(port.name, port.id))];
  for (const [select, map, label] of [[midiIn, access.inputs, "Select FM-1 input"], [midiOut, access.outputs, "Select FM-1 output"]]) {
    options(select, ports(map, label));
    if (!select.value && select.options.length === 2) select.selectedIndex = 1;
  }
  refresh();
}

get("voice-midi-connect").addEventListener("click", () => task(async () => {
  const next = await navigator.requestMIDIAccess({ sysex: true });
  access?.removeEventListener("statechange", refreshMidi);
  access = next;
  access.addEventListener("statechange", refreshMidi);
  refreshMidi();
}));
midiIn.addEventListener("change", refresh);
midiOut.addEventListener("change", refresh);

const fm1Banks = { 0: ["Preset 1", 128], 1: ["Preset 2", 128], 2: ["Custom", 6], 3: ["Bank 3", 37], 4: ["Internal", 64] };
midiBank.addEventListener("change", () => {
  midiProgram.max = fm1Banks[midiBank.value][1];
  midiProgram.value = 1;
});
async function captureFm1(entire) {
  if (read) return;
  const input = access?.inputs.get(midiIn.value);
  const output = access?.outputs.get(midiOut.value);
  if (!input || !output || (!entire && !midiProgram.reportValidity())) return;
  const bank = Number(midiBank.value);
  const [name, count] = fm1Banks[bank];
  const first = entire ? 0 : midiProgram.valueAsNumber - 1;
  const limit = entire ? count : first + 1;
  const controller = new AbortController();
  read = controller;
  refresh();
  await task(async () => {
    await Promise.all([input.open(), output.open()]);
    const records = [];
    for (let program = first; program < limit; program++) {
      report(`Reading FM-1 ${name}, slot ${program + 1}…`);
      const voice = await readFm1Voice(input, output, bank, program, controller.signal);
      if (voice) records.push(voice);
    }
    if (!records.length) throw new Error("The selected bank or slot has no voice data.");
    addLibrary(`FM-1 · ${name}`, records);
    report(`Read ${records.length} voices from the FM-1.`);
  });
  if (controller.signal.aborted) { error(null); report("FM-1 read cancelled."); }
  read = null;
  refreshMidi();
}
get("voice-midi-read").addEventListener("click", () => captureFm1(false));
get("voice-midi-bank-read").addEventListener("click", () => captureFm1(true));
get("voice-midi-cancel").addEventListener("click", () => read?.abort());

function integerField(label, value, min, max, change) {
  const field = document.createElement("input");
  Object.assign(field, { type: "number", min, max, value, step: 1 });
  field.addEventListener("change", () => {
    if (!field.value || !field.checkValidity()) {
      error(new Error(`${label} needs a whole number from ${min} to ${max}.`));
      field.value = value;
      return;
    }
    error(null);
    change(field.valueAsNumber);
  });
  return labeled(label, field);
}
function labeled(label, field) {
  const wrapper = document.createElement("label");
  wrapper.append(label, field);
  return wrapper;
}

function voiceChanged(voice) {
  if (targets.slice(0, 2).some(bank => bank.voices.includes(voice))) targetFoldersChanged = true;
  options(sourceSlot, slots(selectedBank().voices));
  refreshTarget();
}

function selectVoice() {
  const voice = selectedVoice();
  const fields = get("voice-fields");
  fields.replaceChildren();
  if (voice) {
    for (const [title, offset, count] of [["Voice name", 0, 8], ["Element name", COMMON_BYTES, 10]]) {
      const field = document.createElement("input");
      Object.assign(field, { type: "text", maxLength: count,
        value: String.fromCharCode(...voice.subarray(offset, offset + count)).trimEnd() });
      field.addEventListener("change", () => {
        if (/[^ -~]/.test(field.value)) { error(new Error("Use printable ASCII for Yamaha voice names.")); return; }
        voice.set(Uint8Array.from(field.value.padEnd(count, " "), char => char.charCodeAt(0)), offset);
        error(null);
        voiceChanged(voice);
      });
      fields.append(labeled(title, field));
    }
    fields.append(integerField("Voice level", voice[9], 0, 127, next => { voice[9] = next; voiceChanged(voice); }));
    if (base) {
      const { part } = presetMaps(base.image);
      for (const [title, address, neutral, min, max] of [
        ["Transpose", 8, 64, -24, 24], ["Volume", 11, 0, 0, 127], ["Pan", 14, 64, -64, 63],
        ["Dry level", 17, 0, 0, 127], ["Chorus send", 18, 0, 0, 127], ["Reverb send", 19, 0, 0, 127],
        ["Variation send", 20, 0, 0, 127], ["Bend up", 35, 64, -24, 24], ["Bend down", 104, 64, -24, 24],
        ["Portamento time", 97, 0, 0, 127],
      ]) {
        const index = part.indexOf(address);
        if (index < 0) continue;
        const offset = 15 + index;
        fields.append(integerField(title, voice[offset] - neutral, min, max, next => {
          voice[offset] = next + neutral;
          voiceChanged(voice);
        }));
      }
    }
    for (const [name, at] of Object.entries({ Pressure: 11, Filter: 15, Amplitude: 19, Embouchure: 23,
      Tonguing: 29, Scream: 33, "Breath noise": 37, Growl: 41, "Throat formant": 45,
      "Harmonic enhancer": 49, Damping: 53, Absorption: 57 })) {
      const offset = COMMON_BYTES + at;
      fields.append(integerField(name + " controller source", voice[offset], 0, 98, next => {
        voice[offset] = next;
        voiceChanged(voice);
      }));
      const depth = (voice[offset + 1] & 1) * 128 + (voice[offset + 2] & 127);
      fields.append(integerField(name + " depth", depth >= 128 ? depth - 256 : depth, -127, 127, next => {
        voice[offset + 1] = (next & 255) >> 7;
        voice[offset + 2] = next & 127;
        voiceChanged(voice);
      }));
    }
  }
  sendToModel();
  refresh();
}

function sendToModel() {
  const voice = selectedVoice();
  if (voice && modelPort) {
    modelEditing = voice;
    modelPort.postMessage({ kind: "voice", revision: ++modelRevision, record: voice.slice(0, VOICE_BYTES) });
  }
}

get("voice-model").addEventListener("toggle", () => {
  if (get("voice-model").open && !modelFrame.hasAttribute("src")) modelFrame.src = "./vendor/vl-model/index.html";
});
modelFrame.addEventListener("load", () => {
  modelPort?.close();
  const channel = new MessageChannel();
  modelPort = channel.port1;
  modelPort.onmessage = ({ data }) => {
    if (data?.kind === "ready") {
      sendToModel();
    } else if (data?.kind === "apply-model" && data.revision === modelRevision && selectedVoice() === modelEditing &&
        data.element instanceof Uint8Array &&
        data.element.length === VOICE_BYTES - COMMON_BYTES) {
      modelEditing.set(data.element, COMMON_BYTES);
      voiceChanged(modelEditing);
      report(`Updated the physical model for ${voiceName(modelEditing)}.`);
    }
  };
  modelFrame.contentWindow.postMessage({ kind: "vl-model-port" }, "*", [channel.port2]);
});
refresh();

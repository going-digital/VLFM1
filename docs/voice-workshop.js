import { buildEditedVoices } from "./install.js";
import { readRomBanks, replaceRomBanks, ROM_VOICES, VOICE_BYTES, WINDLIST_VOICES } from "./rom-patches.js";
import { COMMON_BYTES, presetMaps, readVoiceFile, saveCustomSysex, saveVoiceFile, voiceName } from "./voice-files.js";
import { INTERNAL_SLOTS, saveInternalDump } from "./internal-sysex.js";
import { readFm1Voice, readInternalSlot, receiveInternalDump, writeInternalSlot } from "./voice-midi.js";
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
const midiDevice = get("voice-midi-device");
const modelFrame = get("voice-model-frame");

const targetNames = ["Preset 1", "Preset 2", "Bank 3"];
const targets = targetNames.map(name => ({ name, voices: [] }));
const libraries = [...targets];
let base, access, transfer, modelPort, modelEditing;
let modelRevision = 0;
let busy = false;
let targetFoldersChanged = false;

const selectedBank = () => libraries[Number(sourceBank.value)];
const selection = () => selectedBank()?.voices[Number(sourceSlot.value)];
const selectedVoice = () => selectedBank()?.native ? undefined : selection();
const selectedInternal = () => selectedBank()?.native ? selection() : undefined;
const completeInternalBank = () => Boolean(selectedInternal() && selectedBank().voices.length === INTERNAL_SLOTS);
const midiNative = () => midiBank.value === "native";
const slotCount = count => `${count} INTERNAL ${count === 1 ? "slot" : "slots"}`;
const report = message => { get("voice-status").textContent = message; };
const error = cause => { get("voice-error").textContent = cause ? cause.message : ""; };

function options(select, list, preferred = select.value) {
  select.replaceChildren(...list);
  if (list.some(option => option.value === preferred)) select.value = preferred;
  else if (list.length) select.selectedIndex = 0;
}

function slots(voices, native = false) {
  return voices.map((voice, i) => {
    const slot = native ? voice.slot : i;
    const name = voiceName(native ? voice.payload : voice);
    return new Option(`${String(slot + 1).padStart(3, "0")}  ${name}`, i);
  });
}

function refreshSlots(preferred) {
  const bank = selectedBank();
  options(sourceSlot, slots(bank?.voices ?? [], bank?.native), preferred);
}

function refresh() {
  const voice = selectedVoice();
  const internal = selectedInternal();
  const native = midiNative();
  const destination = targets[Number(targetBank.value)];
  get("voice-source").disabled = (!voice && !internal) || busy;
  get("voice-destination").disabled = !!internal || !destination?.voices.length || busy;
  get("voice-copy").disabled = !voice || !destination?.voices.length;
  get("voice-copy-bank").disabled = !voice || !destination?.voices.length ||
    selectedBank().voices.length > destination.voices.length - Number(targetSlot.value);
  get("voice-parameters").hidden = !voice;
  get("voice-model").hidden = !voice;
  const model = get("voice-internal-model");
  model.hidden = !internal;
  if (internal) {
    const bank = ["Preset 1", "Preset 2", "Custom"][internal.payload[0x3b]];
    model.textContent = bank ? `Referenced model · ${bank}, program ${internal.payload[0x3c] + 1}` : "Referenced Yamaha model";
  }
  get("voice-save").hidden = !!internal;
  get("voice-save-syx").textContent = internal ? "Save INTERNAL slot (.syx)" : "Save Yamaha Custom SysEx";
  get("voice-bank-save").textContent = internal ? "Save 64-slot INTERNAL bank (.syx)" : "Save bank file";
  get("voice-bank-save").disabled = Boolean(internal && !completeInternalBank());
  get("voice-windlist").hidden = !!internal || selectedBank()?.voices.length !== WINDLIST_VOICES || selectedBank() === targets[2];
  get("voice-save-rom").disabled = busy || !base;
  get("voice-build").disabled = busy || !base || targets[2].voices.length !== WINDLIST_VOICES;
  midiIn.disabled = !access || busy;
  midiOut.disabled = !access || busy;
  midiBank.disabled = busy;
  midiProgram.disabled = busy;
  midiDevice.disabled = busy;
  const canReceive = access && !transfer && !busy && midiIn.value;
  const canRead = canReceive && midiOut.value;
  get("voice-midi-native").hidden = !native;
  get("voice-midi-read").disabled = !canRead;
  get("voice-midi-bank-read").disabled = !canRead;
  get("voice-midi-receive").hidden = !native;
  get("voice-midi-receive").disabled = !canReceive;
  get("voice-midi-send").hidden = !native;
  get("voice-midi-send").disabled = !canRead || !internal;
  get("voice-midi-bank-send").hidden = !native;
  get("voice-midi-bank-send").disabled = !canRead || !completeInternalBank();
  get("voice-midi-cancel").hidden = !transfer;
  get("voice-midi-connect").disabled = !navigator.requestMIDIAccess || busy;
}

function refreshSource(preferred) {
  options(sourceBank, libraries.flatMap((bank, i) => bank.voices.length ? [new Option(bank.name, i)] : []), preferred);
  refreshSlots();
  selectVoice();
}

function refreshTarget() {
  options(targetBank, targets.flatMap((bank, i) => bank.voices.length ? [new Option(bank.name, i)] : []));
  options(targetSlot, slots(targets[Number(targetBank.value)]?.voices ?? []));
  refresh();
}

function addLibrary(name, records, native = false) {
  const voices = records.map(voice => native ? { ...voice, payload: voice.payload.slice() } : voice.slice());
  libraries.push({ name, voices, native });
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
        imports.push([bank.name, bank.records, bank.native]);
      }
    }
    for (const [name, records, native] of imports) addLibrary(name, records, native);
    if (!targets[2].voices.length) {
      const windlist = imports.find(([name, records, native]) => !native && /^best-of$/i.test(name) && records.length === WINDLIST_VOICES);
      if (windlist) {
        targets[2].voices = windlist[1].map(voice => voice.slice());
        refreshSource("2");
      }
    }
    refreshTarget();
    const count = imports.reduce((total, [, records]) => total + records.length, 0);
    report(`Added ${count} ${count === 1 ? "voice" : "voices"} to the library.`);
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
  refreshSlots("0");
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
  const internal = selectedInternal();
  if (internal) {
    download(`Yamaha-INTERNAL-${String(internal.slot + 1).padStart(2, "0")}.syx`, saveInternalDump([internal]));
  } else {
    const voice = selectedVoice();
    download((voiceName(voice) || "voice").replace(/[^\w -]/g, "_") + ".syx", saveCustomSysex(voice));
  }
}));
get("voice-bank-save").addEventListener("click", () => task(async () => {
  const bank = selectedBank();
  if (bank.native) download("Yamaha-INTERNAL-bank.syx", saveInternalDump(bank.voices));
  else download(bank.name.replace(/[^\w -]/g, "_") + ".vlbank", saveVoiceFile(bank.name, bank.voices));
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
  if (!access || transfer) return;
  const ports = (map, label) => [new Option(label, ""), ...livePorts(map).map(port => new Option(port.name, port.id))];
  for (const [select, map, label] of [[midiIn, access.inputs, "Select MIDI input"], [midiOut, access.outputs, "Select MIDI output"]]) {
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
  midiProgram.max = midiNative() ? INTERNAL_SLOTS : fm1Banks[midiBank.value][1];
  midiProgram.value = midiNative() ? (selectedInternal()?.slot ?? 0) + 1 : 1;
  refresh();
});

async function midiTransfer(input, output, action, cancelled = () => "MIDI transfer cancelled.") {
  if (transfer || busy || !input) return;
  const controller = new AbortController();
  transfer = controller;
  await task(async () => {
    await Promise.all([input.open(), output?.open()]);
    controller.signal.throwIfAborted();
    await action(controller.signal);
  });
  if (controller.signal.aborted) { error(null); report(cancelled()); }
  transfer = null;
  refreshMidi();
}

async function captureMidi(entire) {
  const input = access?.inputs.get(midiIn.value);
  const output = access?.outputs.get(midiOut.value);
  const native = midiNative();
  if (!output || (!entire && !midiProgram.reportValidity()) || (native && !midiDevice.reportValidity())) return;
  const bank = Number(midiBank.value);
  const [name, count] = native ? ["Yamaha INTERNAL", INTERNAL_SLOTS] : fm1Banks[bank];
  const device = midiDevice.valueAsNumber - 1;
  const first = entire ? 0 : midiProgram.valueAsNumber - 1;
  const limit = entire ? count : first + 1;
  await midiTransfer(input, output, async signal => {
    const records = [];
    for (let program = first; program < limit; program++) {
      report(`Reading ${name}, slot ${program + 1}…`);
      const voice = native ? await readInternalSlot(input, output, program, device, signal)
        : await readFm1Voice(input, output, bank, program, signal);
      if (voice) records.push(voice);
    }
    if (!records.length) throw new Error("The selected bank or slot has no voice data.");
    addLibrary(native ? name : `FM-1 · ${name}`, records, native);
    report(native ? `Read ${slotCount(records.length)}.` : `Read ${records.length} voices from the FM-1.`);
  });
}

async function receiveInternal() {
  if (!midiNative() || !midiDevice.reportValidity()) return;
  const input = access?.inputs.get(midiIn.value);
  const device = midiDevice.valueAsNumber - 1;
  await midiTransfer(input, null, async signal => {
    report("Waiting for Yamaha UTIL → DUMPOUT → INTERNL. Send one slot or ALL.");
    const records = await receiveInternalDump(input, device, signal,
      count => report(`Received ${slotCount(count)}…`));
    addLibrary("Received Yamaha INTERNAL", records, true);
    report(`Received ${slotCount(records.length)}.`);
  });
}

async function sendInternal(entire) {
  const input = access?.inputs.get(midiIn.value);
  const output = access?.outputs.get(midiOut.value);
  const internal = selectedInternal();
  if (!midiNative() || !internal || !input || !output || !midiDevice.reportValidity() ||
      (entire ? !completeInternalBank() : !midiProgram.reportValidity())) return;
  const device = midiDevice.valueAsNumber - 1;
  const slots = entire ? selectedBank().voices.map(record => ({ record, slot: record.slot }))
    : [{ record: internal, slot: midiProgram.valueAsNumber - 1 }];
  const destination = entire ? "all 64 INTERNAL slots" : `INTERNAL slot ${slots[0].slot + 1}`;
  if (!window.confirm(`Replace ${destination} on ${output.name || output.id} (Yamaha device ${device + 1})?`)) return;
  let verified = 0;
  const tally = () => `${verified} of ${slots.length} slots verified.`;
  await midiTransfer(input, output, async signal => {
    try {
      for (const { record, slot } of slots) {
        report(`Writing INTERNAL slot ${slot + 1} · ${tally()}`);
        await writeInternalSlot(input, output, record, slot, device, signal);
        verified++;
      }
    } catch (cause) {
      report(tally());
      throw cause;
    }
    report(`INTERNAL transfer complete. ${tally()}`);
  }, () => `Transfer cancelled. ${tally()}`);
}

get("voice-midi-read").addEventListener("click", () => captureMidi(false));
get("voice-midi-bank-read").addEventListener("click", () => captureMidi(true));
get("voice-midi-receive").addEventListener("click", receiveInternal);
get("voice-midi-send").addEventListener("click", () => sendInternal(false));
get("voice-midi-bank-send").addEventListener("click", () => sendInternal(true));
get("voice-midi-cancel").addEventListener("click", () => transfer?.abort());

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
  refreshSlots();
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

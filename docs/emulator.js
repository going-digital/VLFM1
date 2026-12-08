// Panel and AudioWorklet integration adapted from fm1-emu by Joakim Eriksson (MIT).
// See vendor/fm1-emu/LICENSE.
const get = (id) => document.getElementById(id);
const canvas = get("panel");
const start = get("play");
const status = get("emulator-status");
const connect = get("emulator-connect");
const midiInput = get("emulator-midi");
const context = canvas.getContext("2d");

const CLOCK_MHZ = 240;
const PIANO = "awsedftgyhujkolp;'";
const BUTTONS = { z: 0, x: 1, " ": 12, 1: 2, 2: 3, 3: 4, 4: 5, 5: 6, 6: 7, 7: 8, 8: 9, 9: 10, 0: 11 };
const ENCODERS = { ArrowLeft: [0, -1], ArrowRight: [0, 1], ArrowDown: [1, -1], ArrowUp: [1, 1] };
const heldKeys = new Map();
const pointers = new Map();
const holds = new Uint16Array(41);
const encoders = new Int32Array(7);
let volume = 900;
let firmware, session, runtime, midi;

export function setFirmware(packageToPlay) {
  stop();
  firmware = packageToPlay;
  start.disabled = !firmware;
  status.textContent = firmware ? "Ready to start." : "Choose a verified VLFM1 package first.";
}

function stop() {
  const running = session;
  session = null;
  if (running) {
    clearTimeout(running.deadline);
    running.node?.disconnect();
    running.node?.port.close();
    void running.audio.close().catch(() => {});
  }
  pointers.clear();
  heldKeys.clear();
  holds.fill(0);
  encoders.fill(0);
  volume = 900;
  canvas.hidden = true;
  start.textContent = "Start emulator";
}

async function loadRuntime() {
  const response = await fetch(new URL("./vendor/fm1-emu/fm1_web.wasm", import.meta.url));
  if (!response.ok) throw new Error(`Emulator download failed (HTTP ${response.status}).`);
  const wasm = await response.arrayBuffer();
  const { instance } = await WebAssembly.instantiate(wasm, { env: { fm1_jit_compile: () => 0 } });
  return { wasm, panel: instance.exports };
}

function draw(panel, frame) {
  if (frame.lcd) {
    const lcd = panel.panel_lcd();
    new Uint16Array(panel.memory.buffer, lcd, 240 * 240).set(frame.lcd);
  }
  const leds = panel.panel_leds();
  new Float32Array(panel.memory.buffer, leds, holds.length).set(frame.leds);
  for (let id = 0; id < holds.length; id++) panel.panel_set(0, id, Number(holds[id] > 0));
  encoders.forEach((value, knob) => panel.panel_set(1, knob, value));
  panel.panel_set(2, 0, volume);
  const { width, height } = canvas;
  const pixels = panel.panel_draw();
  context.putImageData(new ImageData(new Uint8ClampedArray(panel.memory.buffer, pixels, width * height * 4), width, height), 0, 0);
}

function fail(error) {
  stop();
  status.textContent = error.message;
}

start.addEventListener("click", async () => {
  if (session) {
    stop();
    status.textContent = "Emulator stopped.";
    return;
  }
  if (!firmware) return;

  let running;
  try {
    const audio = new AudioContext({ sampleRate: 44100, latencyHint: "playback" });
    running = session = { audio };
    start.textContent = "Stop emulator";
    status.textContent = "Loading emulator…";
    running.deadline = setTimeout(() => fail(new Error("The emulator did not start. Try again.")), 30000);
    const packageBytes = firmware.bytes;
    runtime ??= loadRuntime().catch((error) => { runtime = null; throw error; });
    const [{ wasm, panel }] = await Promise.all([
      runtime,
      audio.resume(),
      audio.audioWorklet.addModule(new URL("./vendor/fm1-emu/worklet.js", import.meta.url)),
    ]);
    if (session !== running) return;
    running.panel = panel;
    panel.panel_board(0);
    canvas.width = panel.panel_width();
    canvas.height = panel.panel_height();

    const node = running.node = new AudioWorkletNode(audio, "fm1", { numberOfInputs: 0, outputChannelCount: [2] });
    node.port.onmessage = ({ data }) => {
      if (session !== running) return;
      if (data.type === "error" || data.halted) {
        fail(new Error(data.message || "The emulated FM-1 halted."));
      } else if (data.type === "frame") {
        draw(panel, data);
        if (data.lcd && canvas.hidden) canvas.hidden = false;
        if (data.playing && !running.playing) {
          running.playing = true;
          clearTimeout(running.deadline);
          status.textContent = `Playing ${firmware.name} at an emulated ${CLOCK_MHZ} MHz.`;
        }
      }
    };
    node.onprocessorerror = () => {
      if (session === running) fail(new Error("The emulator’s audio processor stopped."));
    };
    node.connect(audio.destination);
    node.port.postMessage({ type: "boot", seq: 1, wasm, package: packageBytes, mhz: CLOCK_MHZ });
  } catch (error) {
    if (!running || session === running) fail(error);
  }
});

function send(message) {
  if (session?.playing) session.node.port.postMessage(message);
}

function key(id, down) {
  if (down) {
    if (holds[id]++ === 0) send({ type: "key", id, down });
  } else if (holds[id] && --holds[id] === 0) {
    send({ type: "key", id, down });
  }
}

function turn(knob, clicks) {
  if (knob === 7) {
    volume = Math.max(0, Math.min(1023, volume + clicks * 45));
    send({ type: "pot", value: volume });
  } else {
    encoders[knob] += clicks;
    send({ type: "enc", enc: session.panel.panel_enc_id(knob), clicks });
  }
}

function hit(event) {
  const bounds = canvas.getBoundingClientRect();
  return session.panel.panel_hit((event.clientX - bounds.left) * canvas.width / bounds.width,
    (event.clientY - bounds.top) * canvas.height / bounds.height);
}

canvas.addEventListener("pointerdown", (event) => {
  if (!session?.playing || event.button !== 0) return;
  const control = hit(event);
  if (control < 0 || control >= 141) return;
  canvas.focus();
  canvas.setPointerCapture(event.pointerId);
  pointers.set(event.pointerId, { control, y: event.clientY });
  if (control >= 100) key(control - 100, true);
});

canvas.addEventListener("pointermove", (event) => {
  const pointer = pointers.get(event.pointerId);
  if (!pointer) return;
  if (pointer.control < 8) {
    const clicks = Math.trunc((pointer.y - event.clientY) / 12);
    if (clicks) {
      turn(pointer.control, clicks);
      pointer.y -= clicks * 12;
    }
  } else if (pointer.control >= 114) {
    const next = hit(event);
    if (next >= 114 && next < 141 && next !== pointer.control) {
      key(pointer.control - 100, false);
      key(next - 100, true);
      pointer.control = next;
    }
  }
});

function releasePointer(event) {
  const pointer = pointers.get(event.pointerId);
  if (pointer?.control >= 100) key(pointer.control - 100, false);
  pointers.delete(event.pointerId);
}
for (const type of ["pointerup", "pointercancel", "lostpointercapture"]) canvas.addEventListener(type, releasePointer);

canvas.addEventListener("wheel", (event) => {
  if (!session?.playing || !event.deltaY) return;
  const knob = hit(event);
  if (knob < 0 || knob > 7) return;
  event.preventDefault();
  turn(knob, -Math.sign(event.deltaY));
}, { passive: false });

canvas.addEventListener("keydown", (event) => {
  if (!session?.playing || event.ctrlKey || event.metaKey || event.altKey) return;
  if (Object.hasOwn(ENCODERS, event.key)) {
    event.preventDefault();
    turn(...ENCODERS[event.key]);
    return;
  }
  const letter = event.key.toLowerCase();
  const note = PIANO.indexOf(letter);
  const id = note >= 0 ? 21 + note : letter === " " && event.shiftKey ? 13 : BUTTONS[letter];
  if (id === undefined) return;
  event.preventDefault();
  if (event.repeat) return;
  heldKeys.set(event.code, id);
  key(id, true);
});
canvas.addEventListener("keyup", (event) => {
  if (!heldKeys.has(event.code)) return;
  event.preventDefault();
  key(heldKeys.get(event.code), false);
  heldKeys.delete(event.code);
});
canvas.addEventListener("blur", () => {
  for (const id of heldKeys.values()) key(id, false);
  heldKeys.clear();
});

function refreshMidi() {
  const previous = midiInput.value;
  midiInput.replaceChildren(new Option("Off", ""));
  for (const input of midi.inputs.values()) midiInput.add(new Option(input.name || "MIDI input", input.id));
  midiInput.value = midi.inputs.has(previous) ? previous : "";
  midiInput.hidden = false;
  get("emulator-midi-label").hidden = false;
}

connect.disabled = !navigator.requestMIDIAccess;
connect.addEventListener("click", async () => {
  try {
    midi ??= await navigator.requestMIDIAccess();
    midi.onstatechange = refreshMidi;
    refreshMidi();
    connect.hidden = true;
  } catch (error) {
    status.textContent = `MIDI input unavailable. ${error.message}`;
  }
});
midiInput.addEventListener("change", () => {
  for (const input of midi.inputs.values()) {
    input.onmidimessage = input.id === midiInput.value
      ? ({ data }) => send({ type: "midi", bytes: data }) : null;
  }
});

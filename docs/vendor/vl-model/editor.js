// SPDX-License-Identifier: GPL-3.0-only
const { PAGES, used, setUsed, noteRange } = window.VLModel;
const get = (id) => document.getElementById(id);
const page = get("page");
const status = get("status");
const apply = get("apply");
let voice;
let port;
let revision;

function bitWidth(def) {
  if (def.enc === "crf") return voice[VL.COMMON_SIZE + 500] ? 10 : 8;
  return { s7: 7, s8: 8, s9: 9, u14: 14, u7: 7 }[def.enc];
}

function value(def) {
  const bits = bitWidth(def);
  const at = def.cst;
  const raw = bits <= 7 ? voice[at] & 127 : ((voice[at] & ((1 << (bits - 7)) - 1)) << 7) | (voice[at + 1] & 127);
  const signed = def.enc.startsWith("s") || def.enc === "crf";
  return signed && raw >= 1 << (bits - 1) ? raw - (1 << bits) : raw;
}

function write(def, next) {
  const bits = bitWidth(def);
  const at = def.cst;
  const raw = next & ((1 << bits) - 1);
  if (bits > 7) {
    const mask = (1 << (bits - 7)) - 1;
    voice[at] = (voice[at] & ~mask) | (raw >> 7);
    voice[at + 1] = (voice[at + 1] & 128) | (raw & 127);
  } else {
    voice[at] = (voice[at] & 128) | raw;
  }
  apply.disabled = false;
  status.textContent = "Model edits ready to apply.";
}

function control(def, range, changed) {
  const label = document.createElement("label");
  label.append(def.label);
  if (def.title) label.title = def.title;
  const field = document.createElement(def.opts ? "select" : "input");
  const [min, max] = range || [def.min, def.maxV?.(voice) ?? def.max];
  if (def.opts) field.replaceChildren(...def.opts.map((name, i) => new Option(`${name} (${min + i})`, min + i)));
  else {
    field.type = "number";
    field.min = min;
    field.max = max;
    field.step = "1";
  }
  field.value = value(def);
  field.addEventListener("change", () => {
    const next = Number(field.value);
    if (field.value === "" || !Number.isInteger(next) || next < min || next > max) {
      status.textContent = `${def.label} needs a value from ${min} to ${max}.`;
      field.value = value(def);
      return;
    }
    write(def, next);
    changed?.();
  });
  label.append(field);
  return label;
}

function breakpointTable(bp) {
  const section = document.createElement("details");
  const summary = document.createElement("summary");
  const body = document.createElement("div");
  const count = document.createElement("input");
  Object.assign(count, { type: "number", min: 1, max: bp.n, step: 1 });
  const countLabel = document.createElement("label");
  countLabel.append("Breakpoints in use", count);
  const draw = () => {
    const length = used(voice, bp);
    summary.textContent = `Breakpoints (${length} of ${bp.n})`;
    count.value = length;
    body.replaceChildren();
    const fillUnused = () => {
      window.VLModel.pad(voice, bp, length);
      draw();
    };
    for (let i = 0; i < length; i++) {
      const entry = bp.entries[i];
      const line = document.createElement("div");
      line.className = "fields";
      line.append(control(entry.note, noteRange(voice, bp, i, length), fillUnused),
        ...entry.offs.map(def => control(def, null, fillUnused)));
      body.append(line);
    }
  };
  count.addEventListener("change", () => {
    const requested = count.valueAsNumber;
    if (!Number.isInteger(requested) || requested < 1 || requested > bp.n || !setUsed(voice, bp, requested)) {
      status.textContent = "Those breakpoint notes cannot fit above the last used note.";
    } else {
      apply.disabled = false;
      status.textContent = "Model edits ready to apply.";
    }
    draw();
  });
  section.append(summary, countLabel, body);
  draw();
  return section;
}

function draw() {
  const panel = get("model");
  panel.replaceChildren();
  if (!voice) return;
  for (const group of PAGES[Number(page.value)].groups) {
    const section = document.createElement("section");
    const title = document.createElement("h2");
    title.textContent = group.name;
    section.append(title);
    for (const param of group.params) {
      const row = document.createElement("div");
      row.className = "fields";
      row.append(...param.values.map(def => control(def, null, param.refresh ? draw : null)));
      section.append(row);
      if (param.bpInfo) section.append(breakpointTable(param.bpInfo));
    }
    panel.append(section);
  }
}

page.replaceChildren(...PAGES.map(({ name }, i) => new Option(name, i)));
page.addEventListener("change", draw);
apply.addEventListener("click", () => {
  port?.postMessage({ kind: "apply-model", revision, element: voice.slice(VL.COMMON_SIZE) });
  apply.disabled = true;
  status.textContent = "Model edits applied to the selected voice.";
});
window.addEventListener("message", (event) => {
  if (event.source !== window.parent || event.data?.kind !== "vl-model-port" || event.ports.length !== 1) return;
  port?.close();
  port = event.ports[0];
  port.onmessage = ({ data }) => {
    if (data?.kind !== "voice" || !(data.record instanceof Uint8Array) || data.record.length !== 1550) return;
    voice = data.record;
    revision = data.revision;
    apply.disabled = true;
    status.textContent = "";
    draw();
  };
  port.postMessage({ kind: "ready" });
});

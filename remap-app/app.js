// ikarosu remap: stage keymap changes, send them in one batch over VIA/Vial raw HID (WebHID), read every key back.
// Staged changes stay (also across reloads, in localStorage) until the keyboard reports the new value.
import { groups, keyName } from "./keycodes.js";

const $ = (id) => document.getElementById(id);
const VID = 0x04fe, PID = 0x0022, ROWS = 5, COLS = 15;
const STORE = "ikarosu-remap-staged";

let dev = null, layers = 4, layer = 0, selected = null; // selected: "r,c"
let keymap = {};                                         // "l:r,c" -> code
let staged = new Map(JSON.parse(localStorage.getItem(STORE) || "[]")); // "l:r,c" -> {code, error}
let layout = [];                                         // [{rc, x, y, w, h, cap}]

// The physical keycaps of the HHKB Professional HYBRID Type-S JIS, in layout order (layout.json, left to right,
// row by row): what is printed on each key, whatever it's mapped to.
const KEYCAPS = [
  "Esc", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "^", "¥", "BS",
  "Tab", "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "@", "[", "Enter",
  "Control", "A", "S", "D", "F", "G", "H", "J", "K", "L", ";", ":", "]",
  "Shift (left)", "Z", "X", "C", "V", "B", "N", "M", ",", ".", "/", "ろ", "↑", "Shift (right)",
  "Fn (left)", "半角/全角", "◇ (left)", "Alt (left)", "無変換", "Space", "変換", "かな (カタカナ/ひらがな)", "Alt (right)",
  "Fn (right)", "←", "↓", "→",
];

// ---- layout (from the firmware's Vial definition, KLE rows) ----------------------------------------------------
async function loadLayout() {
  const def = await (await fetch("layout.json")).json();
  let y = 0;
  for (const row of def.layouts.keymap) {
    let x = 0, props = {};
    for (const item of row) {
      if (typeof item === "object") { props = item; if (item.x) x += item.x; continue; }
      const w = props.w || 1, h = props.h || 1;
      layout.push({ rc: item, x, y, w, h, cap: KEYCAPS[layout.length] });
      x += w;
      props = {};
    }
    y += 1;
  }
}

function render() {
  const board = $("board"), unit = Math.min(64, (board.clientWidth || 1100) / 15.2);
  board.style.height = unit * 5 + 8 + "px";
  board.innerHTML = "";
  for (const k of layout) {
    const id = `${layer}:${k.rc}`, s = staged.get(id);
    const code = s ? s.code : keymap[id];
    const el = document.createElement("div");
    el.className = "key" + (selected === k.rc ? " sel" : "") + (s ? (s.error ? " failed" : " staged") : "");
    el.id = "key-" + k.rc.replace(",", "-");
    el.dataset.rc = k.rc;
    el.dataset.keycap = k.cap;
    el.dataset.code = code === undefined ? "" : "0x" + code.toString(16).toUpperCase().padStart(4, "0");
    el.dataset.state = s ? (s.error ? "failed" : "staged") : "stored";
    el.setAttribute("role", "button");
    el.setAttribute("aria-label", `${k.cap} key: ${code === undefined ? "unknown" : keyName(code)}${s ? (s.error ? " (failed)" : " (staged)") : ""}`);
    Object.assign(el.style, { left: k.x * unit + "px", top: k.y * unit + "px", width: k.w * unit - 3 + "px", height: k.h * unit - 3 + "px" });
    el.textContent = code === undefined ? "" : keyName(code);
    el.title = `${k.rc}  ${code === undefined ? "" : "0x" + code.toString(16).padStart(4, "0")}`;
    el.onclick = () => { selected = k.rc; render(); };
    board.appendChild(el);
  }
  $("layers").innerHTML = "";
  for (let l = 0; l < layers; l++) {
    const b = document.createElement("button");
    b.textContent = ["Base", "Fn", "Bluetooth", "ANSI"][l] ? `${l}: ${["Base", "Fn", "Bluetooth", "ANSI"][l]}` : `Layer ${l}`;
    b.className = l === layer ? "on" : "";
    b.id = "layer-" + l;
    b.onclick = () => { layer = l; render(); };
    $("layers").appendChild(b);
  }
  $("sel-title").textContent = selected ? `Layer ${layer}, key ${selected}: now ${keyName(keymap[`${layer}:${selected}`] ?? 0)}` : "Select a key on the board";
  renderStaged();
}

function renderStaged() {
  const ul = $("staged");
  ul.innerHTML = "";
  for (const [id, s] of staged) {
    const li = document.createElement("li");
    const [l, rc] = id.split(":");
    li.className = s.error ? "failed" : "";
    li.textContent = `Layer ${l}, ${rc}: ${keyName(keymap[id] ?? 0)} → ${keyName(s.code)}`;
    const x = document.createElement("button");
    x.textContent = "×";
    x.onclick = () => { staged.delete(id); save(); render(); };
    li.appendChild(x);
    if (s.error) { const e = document.createElement("span"); e.className = "err"; e.textContent = s.error; li.appendChild(e); }
    ul.appendChild(li);
  }
  $("count").textContent = staged.size ? `(${staged.size})` : "";
  $("send").disabled = !dev || staged.size === 0;
}

function save() { localStorage.setItem(STORE, JSON.stringify([...staged])); }

function stage(code) {
  if (!selected) return;
  const id = `${layer}:${selected}`;
  if (keymap[id] !== undefined && same(keymap[id], code)) staged.delete(id);
  else staged.set(id, { code });
  save();
  render();
}

const same = (a, b) => a === b || (a <= 1 && b <= 1); // dmk stores KC_NO as transparent

function buildPalette() {
  const p = $("palette");
  for (const [title, codes] of groups) {
    const g = document.createElement("div");
    g.className = "group";
    g.innerHTML = `<h3>${title}</h3>`;
    for (const c of codes) {
      const b = document.createElement("button");
      b.textContent = keyName(c);
      b.id = "kc-0x" + c.toString(16).toUpperCase().padStart(4, "0");
      b.dataset.code = b.id.slice(3);
      b.onclick = () => stage($("shift").checked && c >= 0x04 && c <= 0xa4 ? 0x0200 | c : c);
      g.appendChild(b);
    }
    p.appendChild(g);
  }
  $("hex-set").onclick = () => {
    const v = parseInt($("hex").value.replace(/^0x/i, ""), 16);
    if (Number.isInteger(v) && v >= 0 && v <= 0xffff) stage(v);
  };
}

// ---- HID -------------------------------------------------------------------------------------------------------
let pending = null;
function onReport(e) {
  const r = new Uint8Array(e.data.buffer);
  // VIA replies echo the command byte; Vial's (0xFE) don't (byte 0 is e.g. the unlock state); a refused write
  // comes back as the request with byte 0 = 0xFF.
  const echo = r[0] === pending?.cmd || pending?.cmd === 0xfe || (r[0] === 0xff && r[1] === pending?.req[1]);
  if (pending && echo) {
    const p = pending;
    pending = null;
    clearTimeout(p.timer);
    p.resolve(r);
  }
}

let chain = Promise.resolve();
function request(bytes, timeout = 1500) {
  const run = () => new Promise((resolve, reject) => {
    const req = new Uint8Array(32);
    req.set(bytes);
    pending = { cmd: bytes[0], req, resolve, timer: setTimeout(() => { pending = null; reject(new Error("no reply")); }, timeout) };
    dev.sendReport(0, req).catch((err) => { clearTimeout(pending?.timer); pending = null; reject(err); });
  });
  chain = chain.then(run, run);
  return chain;
}

async function connect() {
  const found = await navigator.hid.requestDevice({ filters: [{ vendorId: VID, productId: PID, usagePage: 0xff60, usage: 0x61 }] });
  if (!found.length) return;
  dev = found[0];
  if (!dev.opened) await dev.open();
  dev.addEventListener("inputreport", onReport);
  $("status").textContent = "Reading the keymap…";
  try {
    layers = (await request([0x11]))[1] || 4;
    await readKeymap();
    $("status").textContent = `Connected: ${dev.productName}, ${layers} layers.`;
  } catch (err) {
    $("status").textContent = "Couldn't read the keymap: " + err.message;
  }
  render();
}

async function readKeymap() {
  const total = layers * ROWS * COLS * 2, buf = new Uint8Array(total);
  for (let off = 0; off < total; off += 28) {
    const size = Math.min(28, total - off);
    const r = await request([0x12, off >> 8, off & 0xff, size]);
    buf.set(r.slice(4, 4 + size), off);
  }
  keymap = {};
  for (let l = 0; l < layers; l++)
    for (const k of layout) {
      const [r, c] = k.rc.split(",").map(Number), i = ((l * ROWS + r) * COLS + c) * 2;
      keymap[`${l}:${k.rc}`] = (buf[i] << 8) | buf[i + 1];
    }
}

const getKey = async (l, r, c) => { const x = await request([0x04, l, r, c]); return (x[4] << 8) | x[5]; };

// ---- unlock (the presence chord) and send ------------------------------------------------------------------------
let cancelled = false;
async function unlock() {
  if ((await request([0xfe, 0x05]))[0] === 1) return true;
  const dlg = $("confirm");
  cancelled = false;
  $("hold").value = 0;
  $("confirm-msg").textContent = "Waiting for the keys…";
  dlg.showModal();
  await request([0xfe, 0x06]);
  const end = Date.now() + 60000;
  try {
    while (Date.now() < end && !cancelled) {
      await new Promise((r) => setTimeout(r, 200));
      const r = await request([0xfe, 0x07]);
      if (r[0] === 1) { $("hold").value = 50; return true; }
      $("hold").value = 50 - Math.min(50, r[2]);
    }
    $("confirm-msg").textContent = cancelled ? "" : "Not confirmed within 60 s.";
    return false;
  } finally {
    setTimeout(() => dlg.close(), 400);
  }
}
$("confirm-cancel").onclick = () => { cancelled = true; };

async function send() {
  $("send").disabled = true;
  try {
    if (!(await unlock())) { $("status").textContent = "Not unlocked: nothing was sent. The changes stay staged."; return; }
    let ok = 0, bad = 0;
    for (const [id, s] of [...staged]) {
      const [l, rc] = id.split(":"), [r, c] = rc.split(",").map(Number);
      try {
        const w = await request([0x05, +l, r, c, s.code >> 8, s.code & 0xff]);
        if (w[0] === 0xff) throw new Error("the keyboard refused it (Vial locked again?)");
        const got = await getKey(+l, r, c);
        keymap[id] = got;
        if (!same(got, s.code)) throw new Error(`the keyboard reports ${keyName(got)} (0x${got.toString(16)})`);
        staged.delete(id);
        ok++;
      } catch (err) {
        staged.set(id, { code: s.code, error: err.message });
        bad++;
      }
      save();
      render();
    }
    $("status").textContent = bad
      ? `${ok} change(s) stored, ${bad} failed and stay staged: send again to retry.`
      : `${ok} change(s) stored and read back. The keyboard saves them to its EEPROM within a second.`;
  } catch (err) {
    $("status").textContent = "Lost the keyboard: " + err.message + ". The changes stay staged; reconnect and send again.";
  } finally {
    renderStaged();
  }
}

// ---- export / import (ikarosu-remap/1, as `ikarosu remap`) ------------------------------------------------------------
function exportFile() {
  const changes = [...staged].map(([id, s]) => {
    const [l, rc] = id.split(":"), [row, col] = rc.split(",").map(Number);
    return { layer: +l, row, col, keycode: "0x" + s.code.toString(16).toUpperCase().padStart(4, "0") };
  });
  const blob = new Blob([JSON.stringify({ format: "ikarosu-remap/1", changes }, null, 2)], { type: "application/json" });
  const a = Object.assign(document.createElement("a"), { href: URL.createObjectURL(blob), download: "ikarosu-remap.json" });
  a.click();
}

async function importFile(file) {
  const f = JSON.parse(await file.text());
  if (f.format !== "ikarosu-remap/1") { $("status").textContent = "Not an ikarosu-remap/1 file."; return; }
  const valid = new Set(layout.map((k) => k.rc));
  for (const ch of f.changes) {
    const rc = `${ch.row},${ch.col}`;
    if (!valid.has(rc)) continue;
    const code = typeof ch.keycode === "string" ? parseInt(ch.keycode.replace(/^0x/i, ""), 16) : ch.keycode;
    const id = `${ch.layer}:${rc}`;
    if (keymap[id] !== undefined && same(keymap[id], code)) staged.delete(id);
    else staged.set(id, { code });
  }
  save();
  render();
}

// ---- wiring -------------------------------------------------------------------------------------------------------
$("connect").onclick = () => connect().catch((e) => ($("status").textContent = e.message));
$("send").onclick = send;
$("discard").onclick = () => { staged.clear(); save(); render(); };
$("export").onclick = exportFile;
$("import").onchange = (e) => e.target.files[0] && importFile(e.target.files[0]);
window.addEventListener("resize", render);
if ("hid" in navigator) {
  navigator.hid.addEventListener("disconnect", (e) => {
    if (e.device === dev) { dev = null; $("status").textContent = "Keyboard disconnected. Staged changes are kept."; renderStaged(); }
  });
} else {
  $("connect").disabled = true;
  $("status").textContent = "This browser has no WebHID: use Chrome or Edge, or `ikarosu remap` on the command line.";
}
await loadLayout();
buildPalette();
render();
fillAgentHelp();

// The key table for the agent instructions (index.html #agent-help), from the same layout the board uses.
function fillAgentHelp() {
  const rows = layout.map((k) => `  #key-${k.rc.replace(",", "-")}  (row,col ${k.rc})  keycap: ${k.cap}`);
  const pal = groups.map(([title, codes]) => `  ${title}: ` + codes.map((c) => `#kc-0x${c.toString(16).toUpperCase().padStart(4, "0")} = ${keyName(c)}`).join(", "));
  $("agent-help").value = $("agent-help").value
    .replace("{{KEYS}}", rows.join("\n"))
    .replace("{{PALETTE}}", pal.join("\n"));
}

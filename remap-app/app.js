// ikarosu remap: stage keymap changes, send them in one batch over VIA/Vial raw HID (WebHID), read every key back.
// Staged changes stay (also across reloads, in localStorage) until the keyboard reports the new value.
import { boardName, groups, keyName } from "./keycodes.js";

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
  "Fn (left)", "HHKB (logo)", "◇", "Alt / Opt (left)", "無変換", "Space", "変換", "Kana", "Alt / Opt (right)",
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
      // KLE secondary rectangle (x2/y2 relative to the key, w2 x h2): the top of the stepped JIS Enter.
      const second = props.w2 ? { x: x + (props.x2 || 0), y: y + (props.y2 || 0), w: props.w2, h: props.h2 || 1 } : null;
      layout.push({ rc: item, x, y, w, h, second, cap: KEYCAPS[layout.length] });
      x += w;
      props = {};
    }
    y += 1;
  }
}

// The board: an original vector drawing (SVG) of the HHKB Professional HYBRID Type-S JIS, built from layout.json and
// styled after the stock keyboard (light case, light alphanumeric keys, gray modifiers). Each key is a <g class="key">
// with the same ids and data attributes the agent instructions describe.
const SVGNS = "http://www.w3.org/2000/svg";
const U = 60, PAD = 18, TAB = 16;            // key unit, case margin, height of the case's back tab (SVG units)
const GRAY = new Set([0, 14, 15, 28, 29, 42, 54, 55, 56, 57, 58, 59, 60, 62, 63, 64, 65, 66, 67, 68]); // layout indices
const svgEl = (tag, attrs) => { const e = document.createElementNS(SVGNS, tag); for (const k in attrs) e.setAttribute(k, attrs[k]); return e; };

function keyShape(k) {
  const g = 3, r = 6; // gap and corner radius
  if (!k.second) return svgEl("rect", { x: k.x * U + g, y: k.y * U + g, width: k.w * U - 2 * g, height: k.h * U - 2 * g, rx: r });
  // the stepped JIS Enter: the wide top part (second) over the narrower two-row lower part
  const t = k.second, x0 = t.x * U + g, x1 = (t.x + t.w) * U - g, y0 = k.y * U + g, y2 = (k.y + k.h) * U - g;
  const xs = k.x * U + g, ym = (k.y + t.h) * U - g;
  return svgEl("path", { d: `M${x0} ${y0} H${x1} V${y2} H${xs} V${ym} H${x0} Z`, "stroke-linejoin": "round" });
}

// One keyboard drawing. opts: { prefix: id prefix, codeOf(rc) -> {code, state}, onKey(rc), selectable, diffOf(rc) }
function drawBoard(container, opts) {
  container.innerHTML = "";
  const W = 15 * U, H = 5 * U;
  const svg = svgEl("svg", { viewBox: `0 0 ${W + 2 * PAD} ${H + 2 * PAD + TAB}`, role: "group", "aria-label": opts.label });
  svg.appendChild(svgEl("path", { class: "case", d:
    `M${PAD * 0.4} ${TAB + 8} Q${PAD * 0.4} ${TAB} ${PAD} ${TAB} H${W * 0.36} V8 Q${W * 0.36} 0 ${W * 0.36 + 8} 0 H${W * 0.62} ` +
    `Q${W * 0.62 + 8} 0 ${W * 0.62 + 8} 8 V${TAB} H${W + PAD} Q${W + PAD * 1.6} ${TAB} ${W + PAD * 1.6} ${TAB + 8} ` +
    `V${H + 2 * PAD + TAB - 8} Q${W + PAD * 1.6} ${H + 2 * PAD + TAB} ${W + PAD} ${H + 2 * PAD + TAB} H${PAD} ` +
    `Q${PAD * 0.4} ${H + 2 * PAD + TAB} ${PAD * 0.4} ${H + 2 * PAD + TAB - 8} Z` }));
  const plate = svgEl("g", { transform: `translate(${PAD},${PAD + TAB})` });
  svg.appendChild(plate);
  layout.forEach((k, i) => {
    const { code, state } = opts.codeOf(k.rc);
    const fn = code === undefined ? "" : keyName(code);
    const g = svgEl("g", {
      id: opts.prefix + k.rc.replace(",", "-"),
      class: "key " + (GRAY.has(i) ? "mod" : "alpha") + (opts.selectable && selected === k.rc ? " sel" : "") +
        (state === "failed" ? " failed" : state === "staged" ? " staged" : "") + (opts.diffOf?.(k.rc) ? " diff" : ""),
      role: "button", tabindex: "0",
      "data-rc": k.rc, "data-keycap": k.cap,
      "data-code": code === undefined ? "" : "0x" + code.toString(16).toUpperCase().padStart(4, "0"),
      "data-state": state,
      "aria-label": `${k.cap} key: ${code === undefined ? "unknown" : fn}${state === "stored" ? "" : ` (${state})`}`,
    });
    const title = svgEl("title", {});
    title.textContent = `${k.cap} (${k.rc})${code === undefined ? "" : ": " + fn + " 0x" + code.toString(16).padStart(4, "0")}`;
    g.appendChild(title);
    g.appendChild(keyShape(k));
    const cx = (k.x + k.w / 2) * U, cy = (k.y + Math.min(k.h, 1) / 2) * U;
    const cap = svgEl("text", { class: "cap", x: (k.second ? k.second.x : k.x) * U + 9, y: k.y * U + 17 });
    cap.textContent = k.cap.replace(/ \((left|right|logo)\)$/, "");
    g.appendChild(cap);
    const label = code === undefined ? "" : boardName(code);
    if (label && label !== cap.textContent) {
      const t = svgEl("text", { class: "fn", x: cx, y: cy + 12, "text-anchor": "middle" });
      t.textContent = label;
      const room = Math.min(k.w, k.second ? k.second.w : k.w) * U - 14; // shrink long labels to fit the keycap
      if (label.length * 8.6 > room) { t.setAttribute("textLength", room); t.setAttribute("lengthAdjust", "spacingAndGlyphs"); }
      g.appendChild(t);
    }
    g.addEventListener("click", () => opts.onKey(k.rc));
    g.addEventListener("keydown", (e) => { if (e.key === "Enter" || e.key === " ") opts.onKey(k.rc); });
    plate.appendChild(g);
  });
  container.appendChild(svg);
}

function render() {
  drawBoard($("board"), {
    prefix: "key-", label: "Keyboard", selectable: true,
    codeOf: (rc) => {
      const id = `${layer}:${rc}`, s = staged.get(id);
      return { code: s ? s.code : keymap[id], state: s ? (s.error ? "failed" : "staged") : "stored" };
    },
    onKey: (rc) => { selected = rc; render(); },
  });
  $("layers").innerHTML = "";
  for (let l = 0; l < layers; l++) {
    const b = document.createElement("button");
    b.textContent = ["Base", "Fn", "Bluetooth", "ANSI"][l] ? `${l} · ${["Base", "Fn", "Bluetooth", "ANSI"][l]}` : `Layer ${l}`;
    b.className = l === layer ? "on" : "";
    b.id = "layer-" + l;
    b.onclick = () => { layer = l; render(); };
    $("layers").appendChild(b);
  }
  const k = layout.find((x) => x.rc === selected);
  $("sel-title").textContent = selected
    ? `Layer ${layer}, ${k ? k.cap : selected} key (${selected}): now ${keyName(keymap[`${layer}:${selected}`] ?? 0)}. Pick a keycode below.`
    : "Select a key on the board, then a keycode below.";
  renderPresets();
  renderStaged();
}

// ---- layouts (presets.json): Stock (Windows) and ikarosu default (for macOS) ------------------------------------
let presets = {}, preset = "stock";
async function loadPresets() {
  presets = await (await fetch("presets.json")).json();
  const ua = navigator.userAgentData?.platform || navigator.platform || "";
  preset = /mac/i.test(ua) ? "ikarosu" : "stock"; // macOS follows ikarosu's defaults; everything else: stock
  for (const name of ["stock", "ikarosu"]) $("preset-" + name).onclick = () => { preset = name; render(); };
  $("preset-apply").onclick = applyPreset;
}

const presetCode = (l, rc) => {
  const v = presets[preset]?.layers[l]?.[rc];
  return v === undefined ? undefined : parseInt(v, 16);
};

function renderPresets() {
  if (!presets[preset]) return;
  for (const name of ["stock", "ikarosu"]) $("preset-" + name).classList.toggle("on", name === preset);
  $("preset-note").textContent = `${presets[preset].name}, layer ${layer}. Outlined keys differ from the keyboard.`;
  drawBoard($("preset-board"), {
    prefix: "preset-key-", label: presets[preset].name, selectable: false,
    codeOf: (rc) => ({ code: presetCode(layer, rc), state: "stored" }),
    diffOf: (rc) => {
      const cur = staged.get(`${layer}:${rc}`)?.code ?? keymap[`${layer}:${rc}`];
      const want = presetCode(layer, rc);
      return cur !== undefined && want !== undefined && !same(cur, want);
    },
    onKey: (rc) => { // copy this key's code onto the selected key (or the same key)
      const code = presetCode(layer, rc);
      if (code === undefined) return;
      if (!selected) selected = rc;
      stage(code);
    },
  });
}

function applyPreset() {
  let n = 0;
  for (let l = 0; l < layers; l++)
    for (const k of layout) {
      const id = `${l}:${k.rc}`, want = presetCode(l, k.rc);
      if (want === undefined || keymap[id] === undefined) continue;
      if (same(keymap[id], want)) { staged.delete(id); continue; }
      staged.set(id, { code: want });
      n++;
    }
  save();
  render();
  status(keymap[`0:${layout[0].rc}`] === undefined
    ? "Connect the keyboard first: the layout is staged against what the keyboard has."
    : `${presets[preset].name}: ${n} key(s) staged. Review them, then Send to keyboard.`);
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
  $("count").textContent = String(staged.size);
  $("count").classList.toggle("has", staged.size > 0);
  $("staged-empty").hidden = staged.size > 0;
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

// A change is critical when its old or new keycode reaches a hardware function (as the firmware decides it:
// ikarosu_vial.c): layer keys and layer-taps, Bluetooth/USB/ANSI/system keycodes, bootloader, power/sleep. Critical
// changes need a fresh A S D F hold on every send, even while Vial is unlocked.
const criticalCode = (c) => (c >= 0x4000 && c <= 0x5fff) || (c >= 0x7000 && c <= 0x7fff) || c === 0x66 || (c >= 0xa5 && c <= 0xa7);
const isCritical = (id, code) => criticalCode(code) || criticalCode(keymap[id] ?? 0);

let sendCount = 0;
function status(text) {
  const t = new Date().toLocaleTimeString();
  $("status").textContent = `[${t}] ${text}`;
}

function buildPalette() {
  const p = $("palette");
  for (const [title, codes] of groups) {
    const g = document.createElement("div");
    g.className = "group";
    g.innerHTML = `<h3>${title}</h3>`;
    const keys = document.createElement("div");
    keys.className = "keys";
    g.appendChild(keys);
    const modGroup = !["Basic", "JIS / language", "F keys", "Keypad"].includes(title);
    for (const c of codes) {
      const b = document.createElement("button");
      b.className = "kc" + (modGroup || (c >= 0x28 && c <= 0x2c) || c === 0x39 || (c >= 0x49 && c <= 0x52) ? " mod" : "");
      b.textContent = keyName(c);
      b.id = "kc-0x" + c.toString(16).toUpperCase().padStart(4, "0");
      b.dataset.code = b.id.slice(3);
      b.onclick = () => stage($("shift").checked && c >= 0x04 && c <= 0xa4 ? 0x0200 | c : c);
      keys.appendChild(b);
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

function setConnected(on) {
  $("dot").classList.toggle("on", on);
  $("connect").textContent = on ? "Disconnect" : "Connect keyboard";
  if (!on) $("lease").textContent = "";
}

async function disconnect() {
  const d = dev;
  dev = null;
  setConnected(false);
  try { await d?.close(); } catch { /* already gone */ }
  status("Disconnected. Staged changes are kept.");
  renderStaged();
}

async function connect() {
  const found = await navigator.hid.requestDevice({ filters: [{ vendorId: VID, productId: PID, usagePage: 0xff60, usage: 0x61 }] });
  if (!found.length) return;
  dev = found[0];
  if (!dev.opened) await dev.open();
  dev.addEventListener("inputreport", onReport);
  status("Reading the keymap…");
  try {
    layers = (await request([0x11]))[1] || 4;
    await readKeymap();
    status(`Connected: ${dev.productName}, ${layers} layers.`);
    setConnected(true);
    refreshLease();
  } catch (err) {
    status("Couldn't read the keymap: " + err.message);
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
  $("hold").setAttribute("value", "0");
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

async function writeKey(id, code) {
  const [l, rc] = id.split(":"), [r, c] = rc.split(",").map(Number);
  const w = await request([0x05, +l, r, c, code >> 8, code & 0xff]);
  if (w[0] === 0xff) return null; // refused: locked, or a critical change without a fresh hold
  const got = await getKey(+l, r, c);
  keymap[id] = got;
  return got;
}

// Critical changes: the keyboard refuses them until the user holds A S D F for this send; retried every 400 ms.
async function writeCritical(id, code) {
  const dlg = $("confirm");
  const end = Date.now() + 60000;
  cancelled = false;
  while (Date.now() < end && !cancelled) {
    const got = await writeKey(id, code);
    if (got !== null) return got;
    if (!dlg.open) {
      $("hold").removeAttribute("value"); // indeterminate: the keyboard reports no progress for this one
      $("confirm-msg").textContent = "This send changes a key that reaches a hardware function (Fn, layers, Bluetooth/USB, " +
        "ANSI mode, system keys): it needs a fresh A S D F hold every time, even while Vial is unlocked.";
      dlg.showModal();
    }
    await new Promise((r) => setTimeout(r, 400));
  }
  return null;
}

async function send() {
  $("send").disabled = true;
  const n = ++sendCount;
  try {
    if (!(await unlock())) { status(`Send #${n}: not unlocked, nothing was sent. The changes stay staged.`); return; }
    let ok = 0, bad = 0;
    // normal changes first, then the critical ones (one fresh hold covers them all for 10 s)
    const entries = [...staged].sort(([a, x], [b, y]) => isCritical(a, x.code) - isCritical(b, y.code));
    for (const [id, s] of entries) {
      try {
        const got = isCritical(id, s.code) ? await writeCritical(id, s.code) : await writeKey(id, s.code);
        if (got === null) throw new Error(isCritical(id, s.code) ? "not confirmed on the keyboard (A S D F)" : "the keyboard refused it (Vial locked again?)");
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
    if ($("confirm").open) setTimeout(() => $("confirm").close(), 400);
    status(bad
      ? `Send #${n}: ${ok} change(s) stored, ${bad} failed and stay staged; send again to retry.`
      : `Send #${n}: ${ok} change(s) stored and read back. The keyboard saves them to its EEPROM within a second.`);
  } catch (err) {
    status(`Send #${n}: lost the keyboard (${err.message}). The changes stay staged; reconnect and send again.`);
  } finally {
    renderStaged();
    refreshLease();
  }
}

// The unlock lease (Vial stays unlocked 10 min after the last write), shown next to Send.
async function refreshLease() {
  if (!dev) { $("lease").textContent = ""; return; }
  try {
    const r = await request([0xfe, 0x05]);
    // Seconds left: {0xFF, high} {0xFF, low} in Vial's last two key pairs (bytes 28-31), so Vial skips them;
    // builds up to 2d29571 sent {high, low} in bytes 30-31.
    const left = r[30] === 0xff ? (r[29] << 8) | r[31] : (r[30] << 8) | r[31];
    $("lease").textContent = r[0] === 1
      ? `Unlocked: ${Math.ceil(left / 60)} min left without a hold for ordinary keys (Fn/layer/Bluetooth/system keys always ask).`
      : "Locked: sending asks you to hold A S D F.";
  } catch { /* busy: next time */ }
}
setInterval(() => { if (dev && !pending && !$("confirm").open) refreshLease(); }, 5000);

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
  if (f.format !== "ikarosu-remap/1") { status("Not an ikarosu-remap/1 file."); return; }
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
$("connect").onclick = () => (dev ? disconnect() : connect()).catch((e) => status(e.message));
$("send").onclick = send;
$("discard").onclick = () => { staged.clear(); save(); render(); };
$("export").onclick = exportFile;
$("import").onchange = (e) => e.target.files[0] && importFile(e.target.files[0]);
window.addEventListener("resize", render);
if ("hid" in navigator) {
  navigator.hid.addEventListener("disconnect", (e) => {
    if (e.device === dev) { dev = null; setConnected(false); status("Keyboard unplugged. Staged changes are kept."); renderStaged(); }
  });
} else {
  $("connect").disabled = true;
  status("This browser has no WebHID: use Chrome or Edge, or `ikarosu remap` on the command line.");
}
await loadLayout();
await loadPresets();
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

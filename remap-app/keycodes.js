// VIA keycodes the remap app offers, grouped for the palette, and names for any code it reads back.
// Codes are VIA's 16-bit values (what the keyboard reports and accepts over raw HID).

const basic = {};
"ABCDEFGHIJKLMNOPQRSTUVWXYZ".split("").forEach((c, i) => (basic[0x04 + i] = c));
"1234567890".split("").forEach((c, i) => (basic[0x1e + i] = c));
Object.assign(basic, {
  0x28: "Enter", 0x29: "Esc", 0x2a: "Bksp", 0x2b: "Tab", 0x2c: "Space", 0x2d: "-", 0x2e: "= (JIS ^)", 0x2f: "[ (JIS @)",
  0x30: "] (JIS [)", 0x31: "\\", 0x32: "# (JIS ])", 0x33: ";", 0x34: "' (JIS :)", 0x35: "` (半角/全角)", 0x36: ",", 0x37: ".",
  0x38: "/", 0x39: "Caps", 0x46: "PrtSc", 0x47: "ScrLk", 0x48: "Pause", 0x49: "Ins", 0x4a: "Home", 0x4b: "PgUp",
  0x4c: "Del", 0x4d: "End", 0x4e: "PgDn", 0x4f: "→", 0x50: "←", 0x51: "↓", 0x52: "↑", 0x53: "NumLk", 0x65: "Menu",
  0x66: "Power", 0x64: "ISO \\",
  0x87: "ろ (Int1)", 0x88: "Kana (PC, Int2)", 0x89: "¥ (Int3)", 0x8a: "変換 (Int4)", 0x8b: "無変換 (Int5)",
  0x90: "かな (Mac, Lang1)", 0x91: "英数 (Lang2)",
  0xe0: "LCtrl", 0xe1: "LShift", 0xe2: "LOpt", 0xe3: "LCmd", 0xe4: "RCtrl", 0xe5: "RShift", 0xe6: "ROpt",
  0xe7: "RCmd",
});
for (let i = 0; i < 12; i++) basic[0x3a + i] = "F" + (i + 1);
for (let i = 0; i < 12; i++) basic[0x68 + i] = "F" + (i + 13);
const kp = ["/", "*", "-", "+", "Enter", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "."];
kp.forEach((c, i) => (basic[0x54 + i] = "KP " + c));

const media = {
  0xa5: "Sys Power", 0xa6: "Sleep", 0xa7: "Wake", 0xa8: "Mute", 0xa9: "Vol+", 0xaa: "Vol−", 0xab: "Next", 0xac: "Prev",
  0xad: "Stop", 0xae: "Play", 0xb0: "Eject", 0xbd: "Bright+", 0xbe: "Bright−",
};

// Mouse keycodes (HHKB Studio: stick buttons, thumbs, pads; offered on boards with mouse: true).
const mouse = {
  0xcd: "Mouse ↑", 0xce: "Mouse ↓", 0xcf: "Mouse ←", 0xd0: "Mouse →", 0xd1: "Button 1", 0xd2: "Button 2",
  0xd3: "Button 3", 0xd4: "Button 4", 0xd5: "Button 5", 0xd9: "Wheel ↑", 0xda: "Wheel ↓", 0xdb: "Wheel ←",
  0xdc: "Wheel →",
};

// Custom keycodes from 0x7E00. The Hybrid's: dmk's HHKB keycodes (vial.json customKeycodes order) and ikarosu's.
// Another board replaces them with its definition's (setCustomNames).
const hybridCustom = {
  0x7e00: "Sys 1 (off)", 0x7e01: "Sys 2 (off)", 0x7e02: "BT 1", 0x7e03: "BT 2", 0x7e04: "BT 3", 0x7e05: "BT 4",
  0x7e06: "BT Pair 1", 0x7e07: "BT Pair 2", 0x7e08: "BT Pair 3", 0x7e09: "BT Pair 4", 0x7e0a: "BT Battery",
  0x7e0b: "BT Power", 0x7e0c: "BT Sleep", 0x7e0d: "BT Pair Last", 0x7e0e: "BT Profile", 0x7e0f: "BT Next",
  0x7e10: "BT / USB", 0x7e11: "Output USB", 0x7e12: "ANSI mode",
};
let custom = hybridCustom, customTitle = "Bluetooth / ikarosu", customFirst = 0x7e02, withMouse = false;

// names: {code: name} or null for the Hybrid's. title: the palette group's heading. mouse: offer the Mouse group.
export function setCustomNames(names, title, mouse) {
  custom = names || hybridCustom;
  customTitle = names ? title : "Bluetooth / ikarosu";
  customFirst = names ? 0x7e00 : 0x7e02; // the Hybrid's Sys 1/2 are not offered
  withMouse = !!mouse;
}

export function keyName(code) {
  if (code === 0x0000) return "None";
  if (code === 0x0001) return "▽";
  if (code < 0x100 && basic[code]) return basic[code];
  if (code < 0x100 && media[code]) return media[code];
  if (code < 0x100 && mouse[code]) return mouse[code];
  if (custom[code]) return custom[code];
  if (code >= 0x5220 && code <= 0x523f) return "MO(" + (code & 0x1f) + ")";
  if (code >= 0x5260 && code <= 0x527f) return "TG(" + (code & 0x1f) + ")";
  if (code >= 0x0100 && code <= 0x1fff) {
    const mods = (code >> 8) & 0x1f, kc = code & 0xff, side = mods & 0x10 ? "R" : "L";
    const names = [];
    if (mods & 1) names.push(side + "Ctl");
    if (mods & 2) names.push(side + "Sft");
    if (mods & 4) names.push(side + "Opt");
    if (mods & 8) names.push(side + "Cmd");
    return names.join("+") + "+" + (basic[kc] || "0x" + kc.toString(16));
  }
  return "0x" + code.toString(16).padStart(4, "0");
}

const range = (a, b) => Array.from({ length: b - a + 1 }, (_, i) => a + i);
export const groups = () => [
  ["Basic", [...range(0x04, 0x27), 0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f, 0x30, 0x31, 0x32, 0x33, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39]],
  ["JIS / language", [0x87, 0x88, 0x89, 0x8a, 0x8b, 0x90, 0x91, 0x35]],
  ["Modifiers", range(0xe0, 0xe7)],
  ["Navigation", [0x4f, 0x50, 0x51, 0x52, 0x4a, 0x4d, 0x4b, 0x4e, 0x49, 0x4c, 0x46, 0x47, 0x48, 0x65, 0x53]],
  ["F keys", [...range(0x3a, 0x45), ...range(0x68, 0x73)]],
  ["Keypad", range(0x54, 0x63)],
  ["Media", Object.keys(media).map(Number)],
  ...(withMouse ? [["Mouse", Object.keys(mouse).map(Number)]] : []),
  ["Layers", [0x5220, 0x5221, 0x5222, 0x5223, 0x5260, 0x5261, 0x5262, 0x5263]],
  [customTitle, Object.keys(custom).map(Number).filter((c) => c >= customFirst)],
  ["Special", [0x0001, 0x0000]],
];

// Short labels for the keyboard drawings: JIS legends where the key exists on this keyboard, short modifier names.
const short = {
  0x2a: "BS", 0x2e: "^", 0x2f: "@", 0x30: "[", 0x32: "]", 0x34: ":", 0x35: "半/全", 0x87: "ろ", 0x88: "Kana", 0x89: "¥",
  0x8a: "変換", 0x8b: "無変換", 0x90: "かな", 0x91: "英数", 0xe0: "Ctrl", 0xe1: "Shift", 0xe2: "Opt ⌥", 0xe3: "Cmd ⌘",
  0xe4: "Ctrl", 0xe5: "Shift", 0xe6: "Opt ⌥", 0xe7: "Cmd ⌘", 0x2c: "Space", 0x39: "Caps",
};
export function boardName(code) {
  if (short[code]) return short[code];
  return keyName(code).replace(/ \((?:JIS|Int|Lang|Mac|PC)[^)]*\)$/, "");
}

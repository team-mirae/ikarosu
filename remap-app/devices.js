// The keyboards the remap app knows, chosen by USB vendor/product ID when one is connected (or by the board switch
// in the header before that). Each brings its Vial definition (KLE layout), keycap legends, layer names and quirks.

// HHKB Professional HYBRID Type-S (JIS) running ikarosu: legends in layout order (layout.json, left to right, row by
// row). On every board the bottom row names what the default keymap sends there (Mac order), and かな is the Mac
// kana key (LANG1), Kana the PC one (Int2, カタカナ/ひらがな).
const HYBRID_CAPS = [
  "Esc", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "^", "¥", "BS",
  "Tab", "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "@", "[", "Enter",
  "Control", "A", "S", "D", "F", "G", "H", "J", "K", "L", ";", ":", "]",
  "Shift (left)", "Z", "X", "C", "V", "B", "N", "M", ",", ".", "/", "ろ", "↑", "Shift (right)",
  "Fn (left)", "HHKB (logo)", "Opt (left)", "Cmd (left)", "英数", "Space", "かな", "Kana", "Opt (right)",
  "Fn (right)", "←", "↓", "→",
];
const HYBRID_GRAY = new Set([0, 14, 15, 28, 29, 42, 54, 55, 56, 57, 58, 59, 60, 62, 63, 64, 65, 66, 67, 68]);

// HHKB Studio (JIS) running ikarosu-studio: printed legends by matrix position (ikarosu-studio docs/spec/keymap.md,
// matrix.md). Pads: two side pads (vertical) and two front pads (horizontal); thumbs below the space bar.
const STUDIO_CAPS = {
  "0,0": "Esc", "0,1": "1", "0,2": "2", "0,3": "3", "0,4": "4", "0,5": "5", "0,6": "6", "0,7": "7", "0,8": "8",
  "0,9": "9", "0,10": "0", "0,11": "-", "0,12": "^", "1,14": "¥", "0,14": "BS",
  "1,0": "Tab", "1,1": "Q", "1,2": "W", "1,3": "E", "1,4": "R", "1,5": "T", "1,6": "Y", "1,7": "U", "1,8": "I",
  "1,9": "O", "1,10": "P", "1,11": "@", "1,12": "[", "2,14": "Enter",
  "2,0": "Control", "2,1": "A", "2,2": "S", "2,3": "D", "2,4": "F", "2,5": "G", "2,6": "H", "2,7": "J", "2,8": "K",
  "2,9": "L", "2,10": ";", "2,11": ":", "2,12": "]",
  "3,0": "Shift (left)", "3,1": "Z", "3,2": "X", "3,3": "C", "3,4": "V", "3,5": "B", "3,6": "N", "3,7": "M",
  "3,8": ",", "3,9": ".", "3,10": "/", "3,11": "ろ", "3,12": "↑", "3,13": "Shift (right)",
  "4,0": "Fn (left)", "4,1": "半角/全角", "4,2": "Opt (left)", "4,3": "Cmd", "4,4": "英数", "4,5": "Space",
  "4,6": "かな", "4,7": "Kana", "4,9": "Opt (right)", "4,10": "Fn (right)", "4,11": "←", "4,12": "↓",
  "4,13": "→",
  "5,4": "Thumb L", "5,5": "Thumb M", "5,6": "Thumb R",
  // pads: SL/SR = side left/right (swipe up/down), FL/FR = front left/right (swipe left/right)
  "7,3": "Pad SL ▲", "7,4": "Pad SL ▼", "7,11": "Pad SR ▲", "7,12": "Pad SR ▼",
  "7,7": "Tap",
  "6,11": "Pad FL ◀", "6,12": "Pad FL ▶", "5,11": "Pad FR ◀", "5,12": "Pad FR ▶",
};
const STUDIO_LIGHT = new Set(["4,5", ...Object.keys(STUDIO_CAPS).filter((rc) => /^[0-3],/.test(rc))]);
const STUDIO_GRAY_ROW03 = new Set(["0,0", "0,14", "1,0", "2,14", "2,0", "3,0", "3,12", "3,13"]);

// REALFORCE RC1 (JIS, C1HJ) running ikarosu-rc1: printed legends by Vial position (row,col = key index / 16, % 16;
// ikarosu-rc1 docs/spec/remap-app.md 3.4, from a photo of the keyboard). rc1-layout.json is the firmware's Vial definition.
const RC1_CAPS = {
  "6,13": "Esc", "6,15": "F1", "7,0": "F2", "7,1": "F3", "7,2": "F4", "7,3": "F5", "7,4": "F6", "7,5": "F7",
  "7,6": "F8", "7,7": "F9", "7,8": "F10", "7,9": "F11", "7,10": "F12", "4,11": "Del",
  "0,0": "E/J", "0,1": "1", "0,2": "2", "0,3": "3", "0,4": "4", "0,5": "5", "0,6": "6", "0,7": "7", "0,8": "8",
  "0,9": "9", "0,10": "0", "0,11": "-", "0,12": "^", "0,13": "¥", "0,14": "BS",
  "0,15": "Tab", "1,0": "Q", "1,1": "W", "1,2": "E", "1,3": "R", "1,4": "T", "1,5": "Y", "1,6": "U", "1,7": "I",
  "1,8": "O", "1,9": "P", "1,10": "@", "1,11": "[", "2,10": "Enter",
  "1,13": "Ctrl", "1,14": "A", "1,15": "S", "2,0": "D", "2,1": "F", "2,2": "G", "2,3": "H", "2,4": "J", "2,5": "K",
  "2,6": "L", "2,7": ";", "2,8": ":", "2,9": "]",
  "2,11": "Shift (left)", "2,13": "Z", "2,14": "X", "2,15": "C", "3,0": "V", "3,1": "B", "3,2": "N", "3,3": "M",
  "3,4": ",", "3,5": ".", "3,6": "/", "3,7": "ろ", "3,8": "Shift (right)", "5,2": "↑",
  "3,9": "Fn", "4,5": "Caps Lock", "4,3": "Opt", "3,11": "Cmd", "4,0": "英数", "3,12": "Space", "4,1": "かな",
  "4,2": "Kana", "3,15": "Fn (right)", "4,14": "←", "5,3": "↓", "5,8": "→",
};
const RC1_GRAY = new Set(["6,13", "4,11", "0,14", "0,15", "1,13", "2,10", "2,11", "3,8", "3,9", "3,15", "4,5", "4,3",
  "3,11", "4,0", "4,1", "4,2", "4,14", "5,2", "5,3", "5,8", "0,0"]);

export const DEVICES = {
  hybrid: {
    id: "hybrid", vendorId: 0x04fe, productId: 0x0022, name: "HHKB Professional HYBRID Type-S (JIS)",
    pick: "HHKB-Hybrid", layoutFile: "layout.json", rows: 5, cols: 15, store: "ikarosu-remap-staged",
    layerNames: ["Base", "Fn", "Bluetooth", "ANSI"], presets: "presets.json", caseStyle: "hybrid",
    capOf: (rc, i) => HYBRID_CAPS[i], grayOf: (rc, i) => HYBRID_GRAY.has(i),
    same: (a, b) => a === b || (a <= 1 && b <= 1), // dmk stores KC_NO as transparent
    customFromDefinition: false,
  },
  studio: {
    id: "studio", vendorId: 0x1209, productId: 0x494c, name: "HHKB Studio (JIS)",
    pick: "HHKB Studio", layoutFile: "studio-layout.json", rows: 8, cols: 15, store: "ikarosu-remap-staged-studio",
    layerNames: ["Base", "Fn", "Fn2 (Scroll)", "Control"], presets: null, caseStyle: "plain",
    capOf: (rc) => STUDIO_CAPS[rc] || rc, grayOf: (rc) => !STUDIO_LIGHT.has(rc) || STUDIO_GRAY_ROW03.has(rc),
    same: (a, b) => a === b, // keycodes are stored as sent
    customFromDefinition: true, // names of 0x7E00-0x7E33 from the definition's customKeycodes
    customTitle: "Studio controls", mouse: true,
    stick: "7,7", // the pointing stick's tap: drawn as the stick, with the keycaps around it notched
  },
  rc1: {
    id: "rc1", vendorId: 0x0853, productId: 0x031a, name: "REALFORCE RC1 (JIS)",
    pick: "REALFORCE C1H", layoutFile: "rc1-layout.json", rows: 8, cols: 16, store: "ikarosu-remap-staged-rc1",
    layerNames: ["Base", "Fn", "Layer 2", "ANSI"], presets: null, caseStyle: "plain",
    capOf: (rc) => RC1_CAPS[rc] || rc, grayOf: (rc) => RC1_GRAY.has(rc),
    same: (a, b) => a === b, // keycodes are stored as sent
    customFromDefinition: true, customLongNames: true, // 0x7E00 "ANSI mode", 0x7E01 "USB" (the definition's names)
    customTitle: "RC1 functions", mouse: false,
    gate: false, // no unlock gate: Vial always reports unlocked and accepts every write without A S D F
    resetCommand: 0x0a, // dynamic keymap reset: all layers back to the firmware's defaults (ikarosu-rc1 vial.md 4)
  },
};

export const deviceFor = (vendorId, productId) =>
  Object.values(DEVICES).find((d) => d.vendorId === vendorId && d.productId === productId);

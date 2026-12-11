// The keyboards the remap app knows, chosen by USB vendor/product ID when one is connected (or by the board switch
// in the header before that). Each brings its Vial definition (KLE layout), keycap legends, layer names and quirks.

// HHKB Professional HYBRID Type-S (JIS) running ikarosu: printed legends in layout order (layout.json, left to
// right, row by row).
const HYBRID_CAPS = [
  "Esc", "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-", "^", "¥", "BS",
  "Tab", "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "@", "[", "Enter",
  "Control", "A", "S", "D", "F", "G", "H", "J", "K", "L", ";", ":", "]",
  "Shift (left)", "Z", "X", "C", "V", "B", "N", "M", ",", ".", "/", "ろ", "↑", "Shift (right)",
  "Fn (left)", "HHKB (logo)", "◇", "Alt / Opt (left)", "無変換", "Space", "変換", "Kana", "Alt / Opt (right)",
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
  "4,0": "Fn (left)", "4,1": "半角/全角", "4,2": "Alt / Opt (left)", "4,3": "◇", "4,4": "英数", "4,5": "Space",
  "4,6": "かな", "4,7": "カタカナ", "4,9": "Alt / Opt (right)", "4,10": "Fn (right)", "4,11": "←", "4,12": "↓",
  "4,13": "→",
  "5,4": "Thumb L", "5,5": "Thumb M", "5,6": "Thumb R",
  // pads: SL/SR = side left/right (swipe up/down), FL/FR = front left/right (swipe left/right)
  "7,3": "Pad SL ▲", "7,4": "Pad SL ▼", "7,11": "Pad SR ▲", "7,12": "Pad SR ▼",
  "7,7": "Tap",
  "6,11": "Pad FL ◀", "6,12": "Pad FL ▶", "5,11": "Pad FR ◀", "5,12": "Pad FR ▶",
};
const STUDIO_LIGHT = new Set(["4,5", ...Object.keys(STUDIO_CAPS).filter((rc) => /^[0-3],/.test(rc))]);
const STUDIO_GRAY_ROW03 = new Set(["0,0", "0,14", "1,0", "2,14", "2,0", "3,0", "3,12", "3,13"]);

export const DEVICES = {
  hybrid: {
    id: "hybrid", vendorId: 0x04fe, productId: 0x0022, name: "HHKB Professional HYBRID Type-S (JIS)",
    pick: "HHKB-Hybrid", layoutFile: "layout.json", rows: 5, store: "ikarosu-remap-staged",
    layerNames: ["Base", "Fn", "Bluetooth", "ANSI"], presets: "presets.json", caseStyle: "hybrid",
    capOf: (rc, i) => HYBRID_CAPS[i], grayOf: (rc, i) => HYBRID_GRAY.has(i),
    same: (a, b) => a === b || (a <= 1 && b <= 1), // dmk stores KC_NO as transparent
    customFromDefinition: false,
  },
  studio: {
    id: "studio", vendorId: 0x1209, productId: 0x494c, name: "HHKB Studio (JIS)",
    pick: "HHKB Studio", layoutFile: "studio-layout.json", rows: 8, store: "ikarosu-remap-staged-studio",
    layerNames: ["Base", "Fn", "Fn2 (Scroll)", "Control"], presets: null, caseStyle: "plain",
    capOf: (rc) => STUDIO_CAPS[rc] || rc, grayOf: (rc) => !STUDIO_LIGHT.has(rc) || STUDIO_GRAY_ROW03.has(rc),
    same: (a, b) => a === b, // keycodes are stored as sent
    customFromDefinition: true, // names of 0x7E00-0x7E33 from the definition's customKeycodes
    stick: "7,7", // the pointing stick's tap: drawn as the stick, with the keycaps around it notched
  },
};

export const deviceFor = (vendorId, productId) =>
  Object.values(DEVICES).find((d) => d.vendorId === vendorId && d.productId === productId);

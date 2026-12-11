# ikarosu remap

A keymap editor for the HHKB Professional HYBRID Type-S (JIS) running ikarosu and the HHKB Studio (JIS) running
[ikarosu-studio](https://github.com/team-mirae/ikarosu-studio). It's a static web page using WebHID
(Chrome or Edge) and the VIA/Vial protocol over the keyboard's raw HID interface. It has no server side, and
nothing leaves the computer.

- **Stage, then send once.** Click a key, pick a keycode; the change is staged (orange). **Send to keyboard**
  unlocks Vial (the keyboard asks you to hold **A S D F**, nothing else, for 2 s; [docs/presence.md](../docs/presence.md)),
  writes every staged key, reads each one back and keeps anything the keyboard didn't confirm staged (red, with the
  reason) for the next send. Staged changes survive a reload or an unplug (localStorage).
- **Export / Import** use the `ikarosu-remap/1` format of `ikarosu remap --target <serial> <file>` (docs/cli.md).
- **Which keyboard:** the page shows the board of the keyboard you connect, picked by its USB ID (`04FE:0022`
  Hybrid, `1209:494C` Studio; `devices.js`). Before connecting, the Hybrid/Studio switch in the header shows either.
  Staged changes are kept per board.
- The Hybrid's board comes from `layout.json`, a copy of the firmware's Vial definition
  (`recovery/keymap/gen_vial_json.py` writes both; the host tests check they match). The Studio's comes from
  `studio-layout.json`, a copy of ikarosu-studio's `docs/spec/vial.json` (copy it again when that changes; the host
  tests check its IDs and that `devices.js` names every key).
- **Studio:** Vial edits the profile selected on the keyboard (Fn2 + 1–4); the keyboard saves it to its EEPROM
  about half a second after the last change. The Layouts card (presets) is Hybrid-only.

## Run it

- **Hosted:** the Vercel project `ikarosu-remap` deploys this directory from `main`.
- **Locally:** `python3 -m http.server 8000 --directory remap-app`, then open http://localhost:8000 in Chrome or Edge
  (WebHID works on localhost).
- **Without a browser:** `ikarosu remap --target <serial> --dump > keymap.json`, edit, then
  `ikarosu remap --target <serial> keymap.json` (writes only what differs).

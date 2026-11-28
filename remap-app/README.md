# ikarosu remap

A keymap editor for the HHKB Professional HYBRID Type-S (JIS) running ikarosu. It's a static web page using WebHID
(Chrome or Edge) and the VIA/Vial protocol over the keyboard's raw HID interface. It has no server side, and
nothing leaves the computer.

- **Stage, then send once.** Click a key, pick a keycode; the change is staged (orange). **Send to keyboard**
  unlocks Vial (the keyboard asks you to hold **A S D F**, nothing else, for 2 s; [docs/presence.md](../docs/presence.md)),
  writes every staged key, reads each one back and keeps anything the keyboard didn't confirm staged (red, with the
  reason) for the next send. Staged changes survive a reload or an unplug (localStorage).
- **Export / Import** use the `ikarosu-remap/1` format of `ikarosu remap --target <serial> <file>` (docs/cli.md).
- The board comes from `layout.json`, a copy of the firmware's Vial definition (`recovery/keymap/gen_vial_json.py`
  writes both; the host tests check they match).

## Run it

- **Hosted:** the Vercel project `ikarosu-remap` deploys this directory from `main`.
- **Locally:** `python3 -m http.server 8000 --directory remap-app`, then open http://localhost:8000 in Chrome or Edge
  (WebHID works on localhost).
- **Without a browser:** `ikarosu remap --target <serial> --dump > keymap.json`, edit, then
  `ikarosu remap --target <serial> keymap.json` (writes only what differs).

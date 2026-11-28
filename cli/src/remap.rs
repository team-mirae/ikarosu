//! `ikarosu remap`: batch keymap changes over VIA/Vial, the same file format as the web remap app
//! (remap-app/). Unlocks Vial first (the presence chord on ikarosu), writes only what differs, reads every key
//! back and reports what the keyboard really stored.
//!
//! File: {"format": "ikarosu-remap/1", "changes": [{"layer": 0, "row": 0, "col": 3, "keycode": "0x0004"}, ...]}
//! `--dump` writes the whole keymap in the same format (every layer, every key of the layout).

use anyhow::{bail, Context, Result};
use hidapi::HidDevice;
use serde_json::{json, Value};

use crate::via;

/// The keyboard's matrix positions, from the Vial definition the firmware is built with.
fn positions() -> Vec<(u8, u8)> {
    let def: Value = serde_json::from_str(include_str!("../../recovery/keyboard/vial.json")).expect("vial.json");
    let mut out = Vec::new();
    for row in def["layouts"]["keymap"].as_array().into_iter().flatten() {
        for key in row.as_array().into_iter().flatten() {
            if let Some(s) = key.as_str() {
                let (r, c) = s.split_once(',').expect("r,c");
                out.push((r.parse().unwrap(), c.parse().unwrap()));
            }
        }
    }
    out
}

pub fn dump(dev: &HidDevice) -> Result<Value> {
    let layers = via::layer_count(dev)?;
    let mut changes = Vec::new();
    for layer in 0..layers {
        for &(row, col) in &positions() {
            let code = via::get_keycode(dev, layer, row, col)?;
            changes.push(json!({"layer": layer, "row": row, "col": col, "keycode": format!("0x{code:04X}")}));
        }
    }
    Ok(json!({"format": "ikarosu-remap/1", "changes": changes}))
}

/// Keycodes that reach a hardware function (as ikarosu_vial.c decides): layer keys and layer-taps, Bluetooth/USB/
/// ANSI/system keycodes, Power, system power/sleep/wake. A change from or to one needs a fresh A S D F hold each time.
fn critical(code: u16) -> bool {
    (0x4000..=0x5FFF).contains(&code) || (0x7000..=0x7FFF).contains(&code) || code == 0x0066 || (0x00A5..=0x00A7).contains(&code)
}

/// Writes one critical change, retrying every 400 ms for 60 s while the keyboard waits for the hold.
fn set_critical(dev: &HidDevice, c: &Change, told: &mut bool) -> Result<()> {
    let start = std::time::Instant::now();
    loop {
        match via::set_keycode(dev, c.layer, c.row, c.col, c.code) {
            Ok(()) => return Ok(()),
            Err(_) if start.elapsed() < std::time::Duration::from_secs(60) => {
                if !*told {
                    println!("this change reaches a hardware function (Fn, layers, Bluetooth/USB, ANSI, system keys):");
                    println!("confirm it on the keyboard: hold A S D F (and nothing else) for 2 seconds");
                    *told = true;
                }
                std::thread::sleep(std::time::Duration::from_millis(400));
            }
            Err(e) => return Err(e.context("not confirmed on the keyboard within 60 s")),
        }
    }
}

struct Change {
    layer: u8,
    row: u8,
    col: u8,
    code: u16,
}

fn parse(file: &Value) -> Result<Vec<Change>> {
    if file["format"] != "ikarosu-remap/1" {
        bail!("not an ikarosu-remap/1 file");
    }
    let valid = positions();
    let mut out = Vec::new();
    for (i, c) in file["changes"].as_array().context("no \"changes\" array")?.iter().enumerate() {
        let num = |k: &str| c[k].as_u64().filter(|v| *v < 256).map(|v| v as u8);
        let (Some(layer), Some(row), Some(col)) = (num("layer"), num("row"), num("col")) else {
            bail!("change {i}: layer, row and col must be small numbers");
        };
        if !valid.contains(&(row, col)) {
            bail!("change {i}: {row},{col} is not a key of this keyboard");
        }
        let code = match &c["keycode"] {
            Value::String(s) => u16::from_str_radix(s.trim_start_matches("0x").trim_start_matches("0X"), 16)
                .with_context(|| format!("change {i}: keycode {s:?}"))?,
            Value::Number(n) => n.as_u64().filter(|v| *v <= 0xFFFF).context("keycode out of range")? as u16,
            _ => bail!("change {i}: keycode must be a hex string or a number"),
        };
        out.push(Change { layer, row, col, code });
    }
    Ok(out)
}

/// Applies the file's changes; returns how many keys changed.
pub fn apply(dev: &HidDevice, file: &Value) -> Result<usize> {
    let wanted = parse(file)?;
    let layers = via::layer_count(dev)?;
    let mut todo = Vec::new();
    for c in &wanted {
        if c.layer >= layers {
            bail!("layer {} doesn't exist (the keyboard has {layers})", c.layer);
        }
        if !via::same_key(via::get_keycode(dev, c.layer, c.row, c.col)?, c.code) {
            todo.push(c);
        }
    }
    if todo.is_empty() {
        println!("nothing to change: the keyboard already has every key in the file");
        return Ok(0);
    }
    println!("{} key(s) to change", todo.len());
    let mut olds = Vec::new();
    for c in &todo {
        olds.push(via::get_keycode(dev, c.layer, c.row, c.col)?);
    }
    // Critical changes first: their hold also unlocks Vial, so the ordinary ones follow without another hold.
    let mut order: Vec<usize> = (0..todo.len()).collect();
    order.sort_by_key(|&i| !(critical(todo[i].code) || critical(olds[i])));
    if !order.iter().any(|&i| critical(todo[i].code) || critical(olds[i])) {
        via::unlock(dev)?;
    }
    let mut failed = 0;
    let mut told = false;
    for &i in &order {
        let c = todo[i];
        let write = if critical(c.code) || critical(olds[i]) {
            set_critical(dev, c, &mut told)
        } else {
            via::set_keycode(dev, c.layer, c.row, c.col, c.code)
        };
        let res = write.and_then(|_| via::get_keycode(dev, c.layer, c.row, c.col));
        match res {
            Ok(got) if via::same_key(got, c.code) => {}
            Ok(got) => {
                failed += 1;
                eprintln!("  layer {} {},{}: wrote 0x{:04X}, the keyboard reports 0x{got:04X}", c.layer, c.row, c.col, c.code);
            }
            Err(e) => {
                failed += 1;
                eprintln!("  layer {} {},{}: {e:#}", c.layer, c.row, c.col);
            }
        }
    }
    if failed > 0 {
        bail!("{failed} of {} change(s) failed; run the same file again to retry them", todo.len());
    }
    println!("{} key(s) changed and read back; the keyboard saves them to EEPROM within a second", todo.len());
    Ok(todo.len())
}

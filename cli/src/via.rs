//! VIA raw HID (usage page 0xFF60 / usage 0x61, 32-byte reports). Only what `reset-keymap` needs, including
//! Vial's unlock (on ikarosu: the presence chord, A S D F held 2 s; docs/presence.md).
//! Command IDs from dmk `dmk_core/features/vial.c`: 0x01 get protocol version, 0x0A EEPROM reset. dmk doesn't
//! handle 0x06 (dynamic keymap reset); its 0x0A resets Vial's storage (keymap, macros, combos) to the build's
//! defaults and saves it. Calibration and the other HHKB settings are stored elsewhere and untouched.

use anyhow::{bail, Result};
use hidapi::{HidApi, HidDevice};
use std::time::{Duration, Instant};

const VIA_USAGE_PAGE: u16 = 0xFF60;
const VIA_USAGE: u16 = 0x61;
const GET_PROTOCOL_VERSION: u8 = 0x01;
const EEPROM_RESET: u8 = 0x0A;

/// VIA interfaces on this VID:PID.
pub fn interfaces(api: &HidApi, vid: u16, pid: u16) -> Vec<std::ffi::CString> {
    api.device_list()
        .filter(|d| d.vendor_id() == vid && d.product_id() == pid)
        .filter(|d| d.usage_page() == VIA_USAGE_PAGE && d.usage() == VIA_USAGE)
        .map(|d| d.path().to_owned())
        .collect()
}

fn request(dev: &HidDevice, cmd: u8) -> Result<[u8; 32]> {
    let mut buf = [0u8; 33]; // [0] = report ID 0
    buf[1] = cmd;
    dev.write(&buf)?;
    let start = Instant::now();
    while start.elapsed() < Duration::from_secs(2) {
        let mut r = [0u8; 32];
        if dev.read_timeout(&mut r, 200)? > 0 && r[0] == cmd {
            return Ok(r);
        }
    }
    bail!("no VIA reply to 0x{cmd:02X}")
}

pub fn protocol_version(dev: &HidDevice) -> Result<u16> {
    let r = request(dev, GET_PROTOCOL_VERSION)?;
    Ok(u16::from_be_bytes([r[1], r[2]]))
}

fn vial(dev: &HidDevice, sub: u8) -> Result<[u8; 32]> {
    let mut buf = [0u8; 33];
    buf[1] = 0xFE;
    buf[2] = sub;
    dev.write(&buf)?;
    let start = Instant::now();
    while start.elapsed() < Duration::from_secs(2) {
        let mut r = [0u8; 32];
        if dev.read_timeout(&mut r, 200)? > 0 {
            return Ok(r);
        }
    }
    bail!("no Vial reply to 0xFE 0x{sub:02X}")
}

/// Vial unlock: status (0x05), start (0x06), poll (0x07) until unlocked, for up to 60 s.
pub fn unlock(dev: &HidDevice) -> Result<()> {
    if vial(dev, 0x05)?[0] == 1 {
        return Ok(());
    }
    println!("unlock on the keyboard: hold A S D F (and nothing else) for 2 seconds");
    vial(dev, 0x06)?;
    let start = Instant::now();
    while start.elapsed() < Duration::from_secs(60) {
        std::thread::sleep(Duration::from_millis(200));
        if vial(dev, 0x07)?[0] == 1 {
            return Ok(());
        }
    }
    bail!("Vial not unlocked within 60 s")
}

pub fn reset_keymap(dev: &HidDevice) -> Result<()> {
    unlock(dev)?;
    request(dev, EEPROM_RESET)?;
    Ok(())
}

/// Number of keymap layers (0x11).
pub fn layer_count(dev: &HidDevice) -> Result<u8> {
    Ok(request_with(dev, &[0x11])?[1])
}

/// The VIA keycode at layer/row/col (0x04).
pub fn get_keycode(dev: &HidDevice, layer: u8, row: u8, col: u8) -> Result<u16> {
    let r = request_with(dev, &[0x04, layer, row, col])?;
    Ok(u16::from_be_bytes([r[4], r[5]]))
}

/// Writes one keycode (0x05). Err if the keyboard refused it (locked: reply 0xFF).
pub fn set_keycode(dev: &HidDevice, layer: u8, row: u8, col: u8, code: u16) -> Result<()> {
    let [hi, lo] = code.to_be_bytes();
    request_with(dev, &[0x05, layer, row, col, hi, lo]).map(|_| ())
}

/// Sends a request and waits for the reply whose first byte echoes the command; a reply starting with 0xFF
/// means the keyboard didn't handle it (on ikarosu: Vial is locked).
fn request_with(dev: &HidDevice, req: &[u8]) -> Result<[u8; 32]> {
    let mut buf = [0u8; 33];
    buf[1..1 + req.len()].copy_from_slice(req);
    dev.write(&buf)?;
    let start = Instant::now();
    while start.elapsed() < Duration::from_secs(2) {
        let mut r = [0u8; 32];
        if dev.read_timeout(&mut r, 200)? == 0 {
            continue;
        }
        if r[0] == req[0] {
            return Ok(r);
        }
        if r[0] == 0xFF && r[1..req.len()] == req[1..] {
            bail!("the keyboard didn't accept VIA 0x{:02X} (locked?)", req[0]);
        }
    }
    bail!("no VIA reply to 0x{:02X}", req[0])
}

/// Two VIA keycodes that mean the same key: KC_NO and KC_TRNS are both stored as "transparent" by dmk.
pub fn same_key(a: u16, b: u16) -> bool {
    a == b || (a <= 1 && b <= 1)
}

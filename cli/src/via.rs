//! VIA raw HID (usage page 0xFF60 / usage 0x61, 32-byte reports). Only what `reset-keymap` needs.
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

pub fn reset_keymap(dev: &HidDevice) -> Result<()> {
    request(dev, EEPROM_RESET)?;
    Ok(())
}

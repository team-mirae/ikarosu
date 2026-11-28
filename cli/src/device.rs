//! Finding keyboards and talking the PFU vendor protocol (interface 2, usage page 0xFF00 / usage 0x01).
//!
//! Request `AA AA cmd chunk len data`, reply `55 55 cmd status chunk len data`, 64-byte reports with
//! report ID 0. Adapted from openhhkb's CLI (CC0). The update framing follows what the official
//! HHKB Keymap Tool sends (openhhkb captures) and dmk's hardware-verified `hhkb_flasher.py`.

use anyhow::{anyhow, bail, Context, Result};
use hidapi::{HidApi, HidDevice};
use std::ffi::CString;
use std::time::{Duration, Instant};

pub const PFU_VID: u16 = 0x04FE;
/// dmk's own VID/PID: a dmk Hybrid image with HHKB_PFU_CHANNEL keeps the PFU vendor interface there, answers
/// 0x02 with the keyboard's factory identity and hands over to Bank 1 on 0xE0 (team-mirae/dmk).
pub const DMK_VID_PID: (u16, u16) = (0xCAFE, 0x4014);
const VENDOR_USAGE_PAGE: u16 = 0xFF00;
const VENDOR_USAGE: u16 = 0x01;

#[derive(Debug, Clone, Default)]
pub struct Info {
    pub type_number: String,
    pub revision: String,
    pub serial: String,
    pub app_version: String,
    pub boot_version: String,
    /// Byte 62 of the 0x02 reply: 0 = application running.
    pub running_state: u8,
}

impl Info {
    fn parse(r: &[u8; 64]) -> Info {
        let s = |a: usize, b: usize| {
            let f = &r[a..b];
            let end = f.iter().position(|&x| x == 0).unwrap_or(f.len());
            String::from_utf8_lossy(&f[..end]).trim().to_string()
        };
        let v = |a: usize| format!("{:X}{:x}.{:x}{:x}", r[a], r[a + 1], r[a + 2], r[a + 3]);
        Info {
            type_number: s(6, 26),
            revision: s(26, 30),
            serial: s(30, 46),
            app_version: v(46),
            boot_version: v(54),
            running_state: r[62],
        }
    }
}

/// One keyboard's PFU vendor interface.
#[derive(Debug, Clone)]
pub struct Found {
    pub vid: u16,
    pub pid: u16,
    pub product: String,
    pub path: CString,
    pub info: Option<Info>,
}

impl Found {
    pub fn id(&self) -> String {
        format!("{:04x}:{:04x}", self.vid, self.pid)
    }
}

/// Every PFU vendor interface on VID 0x04FE or dmk's VID:PID, plus any VID:PID an ikarosu override build
/// recorded (`extra`), each identified with a 0x02 request (read-only).
pub fn discover(api: &mut HidApi, extra: &[(u16, u16)]) -> Result<Vec<Found>> {
    api.refresh_devices()?;
    let mut out = Vec::new();
    for d in api.device_list() {
        let (vid, pid) = (d.vendor_id(), d.product_id());
        if vid != PFU_VID && (vid, pid) != DMK_VID_PID && !extra.contains(&(vid, pid)) {
            continue;
        }
        if d.usage_page() != VENDOR_USAGE_PAGE || d.usage() != VENDOR_USAGE {
            continue;
        }
        out.push(Found {
            vid,
            pid,
            product: d.product_string().unwrap_or("").to_string(),
            path: d.path().to_owned(),
            info: None,
        });
    }
    for f in out.iter_mut() {
        if let Ok(dev) = api.open_path(&f.path) {
            f.info = Pfu::new(dev).info().ok();
        }
    }
    Ok(out)
}

/// The keyboard whose PFU serial is `target`. Errors if none or several answer with it.
pub fn find_target(api: &mut HidApi, extra: &[(u16, u16)], target: &str) -> Result<Found> {
    let all = discover(api, extra)?;
    let hits: Vec<Found> = all
        .into_iter()
        .filter(|f| f.info.as_ref().map(|i| i.serial == target).unwrap_or(false))
        .collect();
    match hits.len() {
        0 => bail!("no connected keyboard reports serial {target:?} (run `ikarosu list`)"),
        1 => Ok(hits.into_iter().next().unwrap()),
        n => bail!("{n} keyboards report serial {target:?}; refusing to guess"),
    }
}

/// Wait for the keyboard with serial `target` to come back (after E0 or E3).
pub fn wait_for_target(api: &mut HidApi, extra: &[(u16, u16)], target: &str, timeout: Duration) -> Result<Found> {
    let start = Instant::now();
    loop {
        if let Ok(f) = find_target(api, extra, target) {
            return Ok(f);
        }
        if start.elapsed() > timeout {
            bail!("the keyboard with serial {target:?} did not come back within {}s", timeout.as_secs());
        }
        std::thread::sleep(Duration::from_millis(500));
    }
}

pub struct Pfu {
    dev: HidDevice,
}

impl Pfu {
    pub fn new(dev: HidDevice) -> Pfu {
        Pfu { dev }
    }

    pub fn open(api: &HidApi, f: &Found) -> Result<Pfu> {
        let dev = api.open_path(&f.path).with_context(|| format!("opening {} vendor interface", f.id()))?;
        Ok(Pfu::new(dev))
    }

    fn write(&self, cmd: u8, chunk: u8, data: &[u8]) -> Result<()> {
        if data.len() > 59 {
            bail!("request data too long ({} bytes)", data.len());
        }
        let mut buf = [0u8; 65]; // [0] = report ID 0
        buf[1..6].copy_from_slice(&[0xAA, 0xAA, cmd, chunk, data.len() as u8]);
        buf[6..6 + data.len()].copy_from_slice(data);
        let n = self.dev.write(&buf)?;
        if n == 0 {
            bail!("HID write returned 0 bytes");
        }
        Ok(())
    }

    fn read(&self, cmd: u8, timeout: Duration) -> Result<[u8; 64]> {
        let start = Instant::now();
        loop {
            let left = timeout.saturating_sub(start.elapsed());
            if left.is_zero() {
                bail!("no reply to 0x{cmd:02X} within {} ms", timeout.as_millis());
            }
            let mut buf = [0u8; 64];
            let n = self.dev.read_timeout(&mut buf, left.as_millis().max(1) as i32)?;
            if n >= 4 && buf[0] == 0x55 && buf[1] == 0x55 && buf[2] == cmd {
                return Ok(buf);
            }
        }
    }

    /// Send a request and require a reply with status 0.
    fn ok(&self, cmd: u8, chunk: u8, data: &[u8], timeout: Duration) -> Result<[u8; 64]> {
        self.write(cmd, chunk, data)?;
        let r = self.read(cmd, timeout)?;
        if r[3] != 0 {
            bail!("keyboard refused 0x{cmd:02X} (reply {})", hex(&r[..6]));
        }
        Ok(r)
    }

    pub fn info(&self) -> Result<Info> {
        let r = self.ok(0x02, 0, &[], Duration::from_secs(2))?;
        Ok(Info::parse(&r))
    }

    /// E0: the application hands over to PFU's updater (Bank 1) and resets. ikarosu builds from the presence
    /// chord on (docs/presence.md) answer status 2 until the user holds A S D F for 2 s: the request is sent
    /// again every 500 ms for up to 60 s. Other firmware answers 0 at once.
    pub fn enter_updater(&self) -> Result<()> {
        let start = Instant::now();
        let mut told = false;
        loop {
            self.write(0xE0, 0, &[])?;
            let r = self.read(0xE0, Duration::from_secs(3))?;
            match r[3] {
                0 => return Ok(()),
                2 if start.elapsed() < Duration::from_secs(60) => {
                    if !told {
                        println!("confirm on the keyboard: hold A S D F (and nothing else) for 2 seconds");
                        told = true;
                    }
                    std::thread::sleep(Duration::from_millis(500));
                }
                2 => bail!("E0 not confirmed on the keyboard within 60 s (hold A S D F, nothing else, for 2 s)"),
                _ => bail!("keyboard refused 0xE0 (reply {})", hex(&r[..6])),
            }
        }
    }

    /// E1–E3: send the whole container to PFU's updater.
    pub fn update(&self, hfb: &[u8], mut progress: impl FnMut(usize, usize)) -> Result<()> {
        // E1: container size (LE32) + its outer CRC + 2 zero bytes, as the official tool sends it.
        let mut e1 = (hfb.len() as u32).to_le_bytes().to_vec();
        e1.extend_from_slice(&hfb[0..2]);
        e1.extend_from_slice(&[0, 0]);
        self.ok(0xE1, 0, &e1, Duration::from_secs(20)).context("E1 (start update, erases Bank 2)")?;

        // E2: everything after the outer CRC, 57 bytes per report: <block LE16> <data>.
        let body = &hfb[2..];
        let mut sent = 0;
        for (seq, chunk) in body.chunks(57).enumerate() {
            let mut d = (seq as u16).to_le_bytes().to_vec();
            d.extend_from_slice(chunk);
            self.ok(0xE2, 0, &d, Duration::from_secs(5))
                .with_context(|| format!("E2 block {seq} (container offset {:#x})", 2 + seq * 57))?;
            sent += chunk.len();
            progress(sent, body.len());
        }
        // E3: end; PFU's updater verifies and restarts.
        self.ok(0xE3, 0, &[], Duration::from_secs(30)).context("E3 (finish update)")?;
        Ok(())
    }
}

pub fn hex(b: &[u8]) -> String {
    b.iter().map(|x| format!("{x:02x}")).collect::<Vec<_>>().join(" ")
}

pub fn parse_vid_pid(s: &str) -> Result<(u16, u16)> {
    let (a, b) = s.split_once(':').ok_or_else(|| anyhow!("expected vid:pid, got {s:?}"))?;
    Ok((u16::from_str_radix(a, 16)?, u16::from_str_radix(b, 16)?))
}

//! `.hfb` container checks for the HHKB Professional HYBRID Type-S JIS.
//!
//! Layout (see docs/recovery-image.md): `[outer CRC-16 LE] [inner CRC-16 LE] [64 KB STM32 Bank 2]
//! [nRF section] ["AHJX01" + version (4)] [FF padding]`. Both CRCs are CRC-16/MCRF4XX
//! (reflected 0x8408, init 0xFFFF): the outer one over `[2..]`, the inner one over `[4..0x10004]`.

use sha2::{Digest, Sha256};

pub const HYBRID_HFB_SIZE: usize = 282_672;
pub const STM32_START: usize = 4;
pub const STM32_END: usize = 4 + 0x10000;
pub const MODEL_ID: &[u8] = b"AHJX01";
/// Bank 2 (the STM32 application) is 64 KiB: dmk's linker script (stm32l072_bank2.ld) and PFU's updater.
pub const BANK2_SIZE: usize = STM32_END - STM32_START;
/// Below this much free Bank 2, `ikarosu build` warns: the next feature may not fit.
pub const BANK2_LOW: usize = 2048;
/// SHA-256 of PFU's official `HHKB820_FW_JP_A249.hfb`.
pub const OFFICIAL_A249_SHA256: &str = "4978c4595f8588b682b2815bf088e99493cd1fe42fbf19909bfb387d3af9634e";

pub fn crc16(data: &[u8]) -> u16 {
    let mut crc: u16 = 0xFFFF;
    for &b in data {
        crc ^= b as u16;
        for _ in 0..8 {
            crc = if crc & 1 != 0 { (crc >> 1) ^ 0x8408 } else { crc >> 1 };
        }
    }
    crc
}

pub fn sha256_hex(data: &[u8]) -> String {
    Sha256::digest(data).iter().map(|b| format!("{b:02x}")).collect()
}

/// What the ikarosu firmware embeds in Bank 2 (`ikarosu_manifest` in pfu_usb.c).
#[derive(Debug, Clone, PartialEq)]
pub struct Manifest {
    pub identity_override: bool,
    /// The report descriptor differs from stock (main build: report 2 is an NKRO bitmap).
    pub nkro_descriptor: bool,
    pub vid: u16,
    pub pid: u16,
    pub country: u8,
    pub type_number: String,
    pub revision: String,
    pub serial: String,
}

impl Manifest {
    /// No type, revision or serial: an unbound build (1.1.0 on), which reports the keyboard's own identity.
    pub fn is_unbound(&self) -> bool {
        self.type_number.is_empty() && self.revision.is_empty() && self.serial.is_empty()
    }
}

/// The version `x.y.z` the clean-room firmware stamps into the image (`IKAROSU|<model>|<x.y.z>-<hash>|END`).
/// None for dmk-based images and images without a stamp.
pub fn firmware_semver(h: &[u8]) -> Option<(u32, u32, u32)> {
    let m = b"IKAROSU|";
    let i = h.windows(m.len()).position(|w| w == m)? + m.len();
    let rest = &h[i..h.len().min(i + 64)];
    let end = rest.windows(4).position(|w| w == b"|END")?;
    let s = std::str::from_utf8(&rest[..end]).ok()?;
    let v = s.split('|').nth(1)?.split('-').next()?;
    let mut it = v.split('.').map(|x| x.parse::<u32>().ok());
    Some((it.next()??, it.next()??, it.next()??))
}

/// The first version whose unbound images answer 0x02 with the keyboard's own identity (EEPROM).
pub const UNBOUND_SINCE: (u32, u32, u32) = (1, 1, 0);

const MANIFEST_MAGIC: &[u8] = b"IKAROSU-MANIFEST";
const MANIFEST_LEN: usize = 63;

fn cstr(b: &[u8]) -> String {
    let end = b.iter().position(|&x| x == 0).unwrap_or(b.len());
    String::from_utf8_lossy(&b[..end]).trim().to_string()
}

pub fn find_manifest(stm32: &[u8]) -> Option<Manifest> {
    let i = stm32.windows(MANIFEST_MAGIC.len()).position(|w| w == MANIFEST_MAGIC)?;
    let m = stm32.get(i..i + MANIFEST_LEN)?;
    if m[16] != 1 {
        return None;
    }
    Some(Manifest {
        identity_override: m[17] & 1 != 0,
        nkro_descriptor: m[17] & 2 != 0,
        vid: u16::from_le_bytes([m[18], m[19]]),
        pid: u16::from_le_bytes([m[20], m[21]]),
        country: m[22],
        type_number: cstr(&m[23..43]),
        revision: cstr(&m[43..47]),
        serial: cstr(&m[47..63]),
    })
}

/// The ikarosu commit (short hash) stamped into the image: `IKAROSU|<model>|<x.y.z>-<hash>|END` (firmware/),
/// or `DMKHHKB1|…` in dmk-based images (older images). None when the stamp has no hash
/// (a tag, or `<date>-dev`).
#[allow(dead_code)] // kept for reading build stamps; no caller since the stable-build check was dropped
pub fn build_commit(h: &[u8]) -> Option<String> {
    let i = [&b"IKAROSU|"[..], &b"DMKHHKB1|"[..]]
        .iter()
        .find_map(|m| h.windows(m.len()).position(|w| w == *m).map(|p| p + m.len()))?;
    let rest = &h[i..h.len().min(i + 64)];
    let end = rest.windows(4).position(|w| w == b"|END")?;
    let s = std::str::from_utf8(&rest[..end]).ok()?;
    let version = s.split('|').nth(1)?;
    let hash = version.rsplit('-').next()?;
    (hash.len() >= 7 && hash.bytes().all(|b| b.is_ascii_hexdigit())).then(|| hash.to_string())
}

#[derive(Debug)]
pub enum Kind {
    /// PFU's official A2.49, byte for byte.
    OfficialA249,
    /// An ikarosu build (has a manifest).
    Ikarosu(Manifest),
    /// Valid container, but neither of the above.
    Unknown,
}

#[derive(Debug)]
pub struct Checked {
    pub kind: Kind,
    pub version: String,
    /// Problems that make installing pointless or unsafe. Never overridable.
    pub errors: Vec<String>,
    /// Risks the user can accept with --ignore-warnings.
    pub warnings: Vec<String>,
}

impl Checked {
    /// The kind for the binding checks: an unbound ikarosu build counts as Unknown (it has no binding to compare).
    pub fn kind_bound(&self) -> &Kind {
        match &self.kind {
            Kind::Ikarosu(m) if m.is_unbound() => &Kind::Unknown,
            k => k,
        }
    }
}

/// The model ID `AHJX01` followed directly by the version bytes (`0A 02 04 09` = A2.49).
fn footer(h: &[u8]) -> Option<(usize, String)> {
    let i = h.windows(MODEL_ID.len()).rposition(|w| w == MODEL_ID)?;
    let v = h.get(i + 6..i + 10)?;
    Some((i, format!("{:X}{:x}.{:x}{:x}", v[0], v[1], v[2], v[3])))
}

/// Bytes of Bank 2 the image uses: the STM32 section without its trailing `FF` padding.
pub fn bank2_used(h: &[u8]) -> usize {
    let bank = &h[STM32_START.min(h.len())..STM32_END.min(h.len())];
    bank.iter().rposition(|&b| b != 0xFF).map_or(0, |i| i + 1)
}

/// Check a container on its own and, if `official` is given, against PFU's A2.49.
pub fn check(h: &[u8], official: Option<&[u8]>) -> Checked {
    let mut errors = Vec::new();
    let mut warnings = Vec::new();
    if h.len() != HYBRID_HFB_SIZE {
        errors.push(format!("size {} bytes, expected {HYBRID_HFB_SIZE} (HHKB Hybrid container)", h.len()));
        return Checked { kind: Kind::Unknown, version: String::new(), errors, warnings };
    }
    let (fi, version) = match footer(h) {
        Some(f) => f,
        None => {
            errors.push("no AHJX01 model ID: not a firmware for the Hybrid Type-S JIS".into());
            return Checked { kind: Kind::Unknown, version: String::new(), errors, warnings };
        }
    };
    let outer = u16::from_le_bytes([h[0], h[1]]);
    if outer != crc16(&h[2..]) {
        errors.push(format!("outer CRC {outer:#06x} doesn't match the contents ({:#06x})", crc16(&h[2..])));
    }
    let inner = u16::from_le_bytes([h[2], h[3]]);
    if inner != crc16(&h[STM32_START..STM32_END]) {
        errors.push(format!("inner (STM32) CRC {inner:#06x} doesn't match ({:#06x})", crc16(&h[STM32_START..STM32_END])));
    }
    let reset = u32::from_le_bytes([h[8], h[9], h[10], h[11]]);
    if !(0x0801_0000..0x0802_0000).contains(&(reset & !1)) || reset & 1 == 0 {
        errors.push(format!("Bank 2 reset vector {reset:#010x} is not a Thumb address inside Bank 2"));
    }

    let kind = if sha256_hex(h) == OFFICIAL_A249_SHA256 {
        Kind::OfficialA249
    } else if let Some(m) = find_manifest(&h[STM32_START..STM32_END]) {
        Kind::Ikarosu(m)
    } else {
        Kind::Unknown
    };

    if !matches!(kind, Kind::OfficialA249) {
        match official {
            Some(o) if o.len() == HYBRID_HFB_SIZE => {
                if h[STM32_END..fi] != o[STM32_END..fi] {
                    errors.push("the nRF (Bluetooth) section differs from the official A2.49: PFU's updater would reject it".into());
                }
            }
            _ => warnings.push(
                "the official A2.49 file isn't available, so the nRF (Bluetooth) section can't be compared with it".into(),
            ),
        }
    }
    if !matches!(kind, Kind::OfficialA249) {
        warnings.push("not PFU's official firmware (SHA-256 differs from HHKB820_FW_JP_A249.hfb)".into());
    }
    if let Kind::Ikarosu(m) = &kind {
        if m.is_unbound() && !firmware_semver(h).is_some_and(|v| v >= UNBOUND_SINCE) {
            errors.push(
                "an unbound image from before 1.1.0: it would answer with a blank identity (build it for the keyboard \
with --target)"
                    .into(),
            );
        }
    }
    match &kind {
        Kind::Ikarosu(m) if m.identity_override => warnings.push(format!(
            "this build presents another USB identity ({:04x}:{:04x}, country {}). The official HHKB Keymap Tool \
won't see the keyboard; the way back is SW6 (archived-docs/20261202/usb-identity.md)",
            m.vid, m.pid, m.country
        )),
        _ => {}
    }
    match &kind {
        Kind::Ikarosu(m) if m.nkro_descriptor => warnings.push(
            "this build's USB descriptors differ from stock (main build: NKRO report, Vial interface and serial \
string): the keyboard no longer looks byte-identical to stock A2.49 on USB; the official tool still sees it".into(),
        ),
        Kind::Unknown => warnings.push("not the official A2.49 and not an ikarosu build: contents unknown".into()),
        _ => {}
    }
    Checked { kind, version, errors, warnings }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn bank2_used_ignores_padding() {
        let mut h = vec![0xFFu8; HYBRID_HFB_SIZE];
        h[STM32_START..STM32_START + 100].fill(0);
        h[STM32_END] = 0; // nRF section: not Bank 2
        assert_eq!(bank2_used(&h), 100);
        h[STM32_END - 1] = 0;
        assert_eq!(bank2_used(&h), BANK2_SIZE);
    }

    #[test]
    fn crc_matches_python_reference() {
        assert_eq!(crc16(b"123456789"), 0x6F91); // CRC-16/MCRF4XX check value
    }

    #[test]
    fn manifest_parses() {
        let mut b = vec![0u8; 10];
        b.extend_from_slice(MANIFEST_MAGIC);
        b.extend_from_slice(&[1, 1, 0x09, 0x12, 0x01, 0x00, 15]);
        let mut f = |s: &str, n: usize| {
            let mut v = s.as_bytes().to_vec();
            v.resize(n, 0);
            b.extend_from_slice(&v);
        };
        f("PD-KB820WS", 20);
        f("A8", 4);
        f("TESTSERIAL", 16);
        let m = find_manifest(&b).unwrap();
        assert!(m.identity_override);
        assert_eq!((m.vid, m.pid, m.country), (0x1209, 0x0001, 15));
        assert_eq!((m.type_number.as_str(), m.revision.as_str(), m.serial.as_str()), ("PD-KB820WS", "A8", "TESTSERIAL"));
    }

    #[test]
    fn firmware_semver_and_unbound() {
        assert_eq!(firmware_semver(b"..IKAROSU|AHJX01|1.1.0-abc1234|END.."), Some((1, 1, 0)));
        assert_eq!(firmware_semver(b"..IKAROSU|AHJX01|1.0.0-dev|END.."), Some((1, 0, 0)));
        assert_eq!(firmware_semver(b"..IKAROSU|AHJX01|26.12.01-a7ecbf7|END.."), Some((26, 12, 1)));
        assert_eq!(firmware_semver(b"..DMKHHKB1|AHJX01|26.11.28-6dbf5e3|END.."), None);
        assert!(firmware_semver(b"..IKAROSU|AHJX01|1.0.0-abc1234|END..") < Some(UNBOUND_SINCE));
        let m = |t: &str, r: &str, s: &str| Manifest {
            identity_override: false, nkro_descriptor: true, vid: 0x04fe, pid: 0x0022, country: 15,
            type_number: t.into(), revision: r.into(), serial: s.into(),
        };
        assert!(m("", "", "").is_unbound());
        assert!(!m("PD-KB820WS", "A8", "TESTSERIAL").is_unbound());
        assert!(!m("", "", "TESTSERIAL").is_unbound());
    }

    #[test]
    fn build_commit_parses() {
        assert_eq!(build_commit(b"..DMKHHKB1|AHJX01|26.11.28-6dbf5e3|END.."), Some("6dbf5e3".into()));
        assert_eq!(build_commit(b"..DMKHHKB1|AHJX01|26.11.27-dev|END.."), None);
        assert_eq!(build_commit(b"..IKAROSU|AHJX01|26.12.01-a7ecbf7|END.."), Some("a7ecbf7".into()));
        assert_eq!(build_commit(b"..IKAROSU|AHJX01|26.12.01-dev|END.."), None);
        assert_eq!(build_commit(b"nothing"), None);
    }

    #[test]
    fn rejects_wrong_size() {
        let c = check(&[0u8; 100], None);
        assert!(!c.errors.is_empty());
    }
}

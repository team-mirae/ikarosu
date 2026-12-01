//! ikarosu: install firmware on the HHKB Professional HYBRID Type-S JIS without the official tool:
//! ikarosu builds, or your own copy of PFU's official firmware to return to stock.
//!
//! Every command that writes needs `--target <serial>`: the PFU serial the keyboard reports in its
//! 0x02 reply (`ikarosu list`). Several keyboards may be connected; only the target is touched.

mod build;
mod device;
mod hfb;
mod remap;
mod via;

use anyhow::{bail, Context, Result};
use clap::{Parser, Subcommand};
use device::{Found, Pfu};
use hidapi::HidApi;
use std::io::Write;
use std::path::{Path, PathBuf};
use std::time::Duration;

#[derive(Parser)]
#[command(name = "ikarosu", version, about = "Install ikarosu or stock firmware on the HHKB Hybrid Type-S JIS")]
struct Cli {
    #[command(subcommand)]
    cmd: Cmd,
}

#[derive(Subcommand)]
enum Cmd {
    /// List connected HHKB Hybrids (read-only: sends only 0x02)
    List,
    /// Install a .hfb: PFU's official firmware (your own copy) or an ikarosu build
    Flash {
        file: PathBuf,
        /// PFU serial of the keyboard to write to (see `ikarosu list`)
        #[arg(long)]
        target: String,
        /// Accept the warnings without asking (for scripts). Errors can't be ignored.
        #[arg(long, visible_alias = "yes")]
        ignore_warnings: bool,
        /// The official A2.49, to compare the nRF section against (default: vendor/ in the repository)
        #[arg(long)]
        official: Option<PathBuf>,
    },
    /// Build a version of ikarosu for one keyboard (no version: the working tree as it is)
    Build {
        /// PFU serial of the keyboard to build for: found in local/*.json, or asked of the connected keyboard (0x02)
        #[arg(long)]
        target: String,
        /// Commit, tag or version number (v<number> tag). Omitted: the working tree as it is
        #[arg(long)]
        version: Option<String>,
        /// main (the feature firmware) or recovery (stock-faithful, no VIA)
        #[arg(long, default_value = "main", value_parser = ["main", "recovery"])]
        variant: String,
    },
    /// Check a .hfb container without a keyboard: the container checks of `flash` (sends nothing)
    Check {
        file: PathBuf,
        /// The official A2.49, to compare the nRF section against (default: vendor/ in the repository)
        #[arg(long)]
        official: Option<PathBuf>,
        /// Also require an ikarosu build bound to a unit (manifest type, revision and serial set)
        #[arg(long)]
        require_bound: bool,
    },
    /// Reset the keymap stored by VIA to the build's default
    ResetKeymap {
        /// PFU serial of the keyboard (see `ikarosu list`)
        #[arg(long)]
        target: String,
    },
    /// Change keys in one batch (an ikarosu-remap/1 file, as the remap app exports), or --dump the keymap
    Remap {
        /// PFU serial of the keyboard (see `ikarosu list`)
        #[arg(long)]
        target: String,
        /// The file with the changes
        file: Option<PathBuf>,
        /// Print the whole keymap as an ikarosu-remap/1 file instead
        #[arg(long)]
        dump: bool,
    },
}

fn main() {
    if let Err(e) = run(Cli::parse()) {
        eprintln!("error: {e:#}");
        std::process::exit(1);
    }
}

/// The repository root (where scripts/build.sh lives), searched upwards from the current directory.
fn repo_root() -> Option<PathBuf> {
    let mut d = std::env::current_dir().ok()?;
    loop {
        if d.join("scripts/build.sh").exists() && d.join("recovery").is_dir() {
            return Some(d);
        }
        if !d.pop() {
            return None;
        }
    }
}

/// VID:PIDs recorded by override builds (local/identities.json), so their keyboards can be found.
fn extra_ids() -> Vec<(u16, u16)> {
    let Some(root) = repo_root() else { return vec![] };
    let Ok(text) = std::fs::read_to_string(root.join("local/identities.json")) else { return vec![] };
    let Ok(v) = serde_json::from_str::<serde_json::Value>(&text) else { return vec![] };
    v.as_array()
        .into_iter()
        .flatten()
        .filter_map(|e| device::parse_vid_pid(&format!("{}:{}", e["vid"].as_str()?, e["pid"].as_str()?)).ok())
        .collect()
}

fn official_path(arg: Option<PathBuf>) -> Option<PathBuf> {
    arg.or_else(|| repo_root().map(|r| r.join("vendor/HHKB820_FW_JP_A249.hfb")))
}

fn read_official(p: &Path) -> Result<Vec<u8>> {
    let b = std::fs::read(p).with_context(|| format!("reading {}", p.display()))?;
    if hfb::sha256_hex(&b) != hfb::OFFICIAL_A249_SHA256 {
        bail!("{} is not PFU's official HHKB820_FW_JP_A249.hfb (SHA-256 mismatch)", p.display());
    }
    Ok(b)
}

fn describe(f: &Found) -> String {
    match &f.info {
        Some(i) => format!(
            "{} rev {}  serial {}  app {}  boot {}  {}  ({} \"{}\")",
            i.type_number,
            i.revision,
            if i.serial.is_empty() { "(none)" } else { &i.serial },
            i.app_version,
            i.boot_version,
            if i.running_state == 0 { "application" } else { "updater" },
            f.id(),
            f.product
        ),
        None => format!("({} \"{}\": no reply to 0x02)", f.id(), f.product),
    }
}

fn build_cmd(target: &str, version: Option<&str>, variant: &str) -> Result<()> {
    let root = repo_root().context("run this inside the ikarosu repository")?;
    let path = build::unit_file(&root, target);
    let unit = match &path {
        Some(p) => {
            let v: serde_json::Value = serde_json::from_str(&std::fs::read_to_string(p)?)?;
            println!("unit: {} ({})", target, p.strip_prefix(&root).unwrap_or(p).display());
            build::Unit {
                type_number: v["type_number"].as_str().unwrap_or_default().to_string(),
                revision: v["revision"].as_str().unwrap_or_default().to_string(),
                serial: target.to_string(),
            }
        }
        None => {
            // Not in local/: ask the keyboard itself (0x02, read-only).
            let mut api = HidApi::new()?;
            let f = device::find_target(&mut api, &extra_ids(), target)
                .context("the serial isn't in local/*.json and no connected keyboard has it")?;
            let i = f.info.clone().unwrap_or_default();
            println!("unit: {} (from the connected keyboard: {} rev {})", target, i.type_number, i.revision);
            build::Unit { type_number: i.type_number, revision: i.revision, serial: target.to_string() }
        }
    };
    if !unit.type_number.starts_with("PD-KB820") {
        bail!("{target} is a {:?}, not an HHKB Hybrid Type-S JIS (PD-KB820*)", unit.type_number);
    }
    let out = build::build(&root, &unit, path.as_deref(), version, variant)?;
    println!("built: {}", out.strip_prefix(&root).unwrap_or(&out).display());
    println!("install: ikarosu flash {} --target {target}", out.strip_prefix(&root).unwrap_or(&out).display());
    Ok(())
}

/// `check`: the container checks `flash` makes before it talks to a keyboard (file only). The serial a build is
/// bound to is not printed, only whether there is one.
fn check_cmd(file: &Path, official: Option<PathBuf>, require_bound: bool) -> Result<()> {
    let img = std::fs::read(file).with_context(|| format!("reading {}", file.display()))?;
    // Given explicitly: it must be PFU's file. Default (vendor/): optional, as in `flash`.
    let off = match &official {
        Some(p) => Some(read_official(p)?),
        None => official_path(None).and_then(|p| read_official(&p).ok()),
    };
    let c = hfb::check(&img, off.as_deref());
    let mut errors = c.errors.clone();
    let label = match &c.kind {
        hfb::Kind::OfficialA249 => "official A2.49".to_string(),
        hfb::Kind::Ikarosu(m) => format!(
            "ikarosu build for {} rev {} ({})",
            m.type_number,
            m.revision,
            if m.serial.is_empty() { "no serial: not bound" } else { "bound to a serial" }
        ),
        hfb::Kind::Unknown => "unknown firmware".to_string(),
    };
    println!("{}: {label}, container version {}", file.display(), c.version);
    if c.errors.is_empty() {
        println!("  Bank 2: {} of {} bytes used", hfb::bank2_used(&img), hfb::BANK2_SIZE);
    }
    if require_bound {
        match &c.kind {
            hfb::Kind::Ikarosu(m) if !m.serial.is_empty() && !m.type_number.is_empty() && !m.revision.is_empty() => {
                if !m.type_number.starts_with("PD-KB820") {
                    errors.push(format!("bound to a {:?}, not an HHKB Hybrid Type-S JIS (PD-KB820*)", m.type_number));
                }
            }
            _ => errors.push("not an ikarosu build bound to a unit".into()),
        }
    }
    for e in &errors {
        eprintln!("  error:   {e}");
    }
    for w in &c.warnings {
        eprintln!("  warning: {w}");
    }
    if !errors.is_empty() {
        bail!("{} error(s)", errors.len());
    }
    println!("  container checks passed");
    Ok(())
}

fn run(cli: Cli) -> Result<()> {
    if let Cmd::Build { target, version, variant } = &cli.cmd {
        return build_cmd(target, version.as_deref(), variant);
    }
    if let Cmd::Check { file, official, require_bound } = &cli.cmd {
        return check_cmd(file, official.clone(), *require_bound);
    }
    let mut api = HidApi::new()?;
    let extra = extra_ids();
    match cli.cmd {
        Cmd::Build { .. } | Cmd::Check { .. } => unreachable!(),
        Cmd::List => {
            let all = device::discover(&mut api, &extra)?;
            if all.is_empty() {
                println!("no HHKB Hybrid found");
            }
            for f in &all {
                println!("{}", describe(f));
            }
            Ok(())
        }
        Cmd::Flash { file, target, ignore_warnings, official } => {
            let img = std::fs::read(&file).with_context(|| format!("reading {}", file.display()))?;
            let off = official_path(official).and_then(|p| read_official(&p).ok());
            let c = hfb::check(&img, off.as_deref());
            let mut errors = c.errors.clone();
            let label = match &c.kind {
                hfb::Kind::OfficialA249 => "official A2.49".to_string(),
                hfb::Kind::Ikarosu(m) => format!("ikarosu build for {} rev {} serial {}", m.type_number, m.revision, m.serial),
                hfb::Kind::Unknown => "unknown firmware".to_string(),
            };
            println!("{}: {label}, container version {}", file.display(), c.version);

            let f = device::find_target(&mut api, &extra, &target)?;
            let info = f.info.clone().unwrap_or_default();
            if !info.type_number.starts_with("PD-KB820") {
                errors.push(format!("target is a {:?}, not an HHKB Hybrid Type-S JIS (PD-KB820*)", info.type_number));
            }
            if let Some(root) = repo_root().filter(|r| build::stable_only(r, &target)) {
                // A production keyboard: PFU's official file, or a stable build only (docs/stable.md).
                match &c.kind {
                    hfb::Kind::OfficialA249 => {}
                    hfb::Kind::Ikarosu(m) => {
                        let variant = if m.nkro_descriptor { "main" } else { "recovery" };
                        let stable = build::stable_builds(&root)?;
                        match hfb::build_commit(&img) {
                            Some(h) if stable.iter().any(|(c, v)| c.starts_with(&h) && v == variant) => {}
                            h => errors.push(format!(
                                "{target} is a production keyboard (stable builds only), and this image ({variant}, commit {}) \
isn't in docs/stable.md",
                                h.as_deref().unwrap_or("unknown")
                            )),
                        }
                        if m.identity_override {
                            errors.push("no USB identity overrides on a production keyboard".into());
                        }
                    }
                    hfb::Kind::Unknown => errors.push(format!("{target} is a production keyboard: unknown firmware refused")),
                }
            }
            if let hfb::Kind::Ikarosu(m) = &c.kind {
                if m.serial != target {
                    errors.push(format!("this build is bound to serial {:?}, not the target {target:?}", m.serial));
                }
                if (m.type_number.as_str(), m.revision.as_str()) != (info.type_number.as_str(), info.revision.as_str()) {
                    errors.push(format!(
                        "this build reports {} rev {}, the target is {} rev {}",
                        m.type_number, m.revision, info.type_number, info.revision
                    ));
                }
            }
            for e in &errors {
                eprintln!("  error:   {e}");
            }
            for w in &c.warnings {
                eprintln!("  warning: {w}");
            }
            if !errors.is_empty() {
                bail!("refusing to install ({} error(s))", errors.len());
            }
            if !c.warnings.is_empty() && !ignore_warnings && !confirm(c.warnings.len())? {
                bail!("not installed");
            }
            install(&mut api, &extra, &target, &img, &label)
        }
        Cmd::Remap { target, file, dump } => {
            let f = device::find_target(&mut api, &extra, &target)?;
            let dev = via_device(&api, &f)?;
            if dump {
                println!("{}", serde_json::to_string_pretty(&remap::dump(&dev)?)?);
                return Ok(());
            }
            let file = file.context("give a file of changes, or --dump")?;
            let v: serde_json::Value = serde_json::from_str(&std::fs::read_to_string(&file)?)
                .with_context(|| format!("reading {}", file.display()))?;
            remap::apply(&dev, &v)?;
            Ok(())
        }
        Cmd::ResetKeymap { target } => {
            let f = device::find_target(&mut api, &extra, &target)?;
            let paths = via::interfaces(&api, f.vid, f.pid);
            match paths.len() {
                0 => bail!(
                    "the target has no VIA interface. Stock firmware and the recovery image don't use VIA \
(the recovery image's keymap is fixed); reset stock keymaps with the official tool"
                ),
                1 => {}
                n => bail!("{n} VIA interfaces share {}; can't tell which is the target, so nothing was reset", f.id()),
            }
            let dev = api.open_path(&paths[0])?;
            let v = via::protocol_version(&dev)?;
            via::reset_keymap(&dev)?;
            println!("keymap reset (VIA protocol {v:#06x}) on {}", describe(&f));
            Ok(())
        }
    }
}

/// The target's VIA interface (exactly one must match its VID:PID).
fn via_device(api: &HidApi, f: &Found) -> Result<hidapi::HidDevice> {
    let paths = via::interfaces(api, f.vid, f.pid);
    match paths.len() {
        0 => bail!("the target has no VIA interface (stock firmware and the recovery image have a fixed keymap)"),
        1 => Ok(api.open_path(&paths[0])?),
        n => bail!("{n} VIA interfaces share {}; can't tell which is the target", f.id()),
    }
}

/// Ask on a terminal; refuse when there's no one to ask (use --yes / --ignore-warnings there).
fn confirm(n: usize) -> Result<bool> {
    use std::io::IsTerminal;
    if !std::io::stdin().is_terminal() {
        bail!("{n} warning(s) and no terminal to ask; pass --yes (or --ignore-warnings) to accept them");
    }
    eprint!("{n} warning(s). Install anyway? Type 'yes' to continue: ");
    std::io::stderr().flush()?;
    let mut line = String::new();
    std::io::stdin().read_line(&mut line)?;
    Ok(line.trim() == "yes")
}

/// E0 (unless PFU's updater is already running), then E1–E3, then wait for the keyboard to restart.
fn install(api: &mut HidApi, extra: &[(u16, u16)], target: &str, img: &[u8], label: &str) -> Result<()> {
    let f = device::find_target(api, extra, target)?;
    println!("target: {}", describe(&f));
    println!("installing: {label}");
    let in_updater = f.info.as_ref().map(|i| i.running_state != 0).unwrap_or(false);
    let f = if in_updater {
        println!("PFU's updater is already running (e.g. after SW6)");
        f
    } else {
        Pfu::open(api, &f)?.enter_updater().context("E0 (hand over to PFU's updater)")?;
        println!("E0 accepted; waiting for PFU's updater...");
        std::thread::sleep(Duration::from_secs(3)); // the old interface can linger before the reset
        device::wait_for_target(api, extra, target, Duration::from_secs(30))?
    };
    let pfu = Pfu::open(api, &f)?;
    let mut last = 0;
    pfu.update(img, |done, total| {
        let pct = done * 100 / total;
        if pct != last {
            last = pct;
            print!("\r  writing {pct:3}%");
            let _ = std::io::stdout().flush();
        }
    })?;
    println!("\r  writing 100%  done");
    drop(pfu);
    println!("waiting for the keyboard to restart...");
    std::thread::sleep(Duration::from_secs(3));
    let back = device::wait_for_target(api, extra, target, Duration::from_secs(60))?;
    println!("now: {}", describe(&back));
    Ok(())
}

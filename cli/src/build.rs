//! `ikarosu build`: build one version of ikarosu, for one keyboard or (1.1.0 on) for any.
//!
//! Without a keyboard the image is not bound: it reports the keyboard's own identity (its factory identity block
//! in the data EEPROM), and only the clean-room firmware (firmware/, 1.1.0 on) can be built that way; the dmk-based
//! builds (recovery, main before 1.0.0) are bound-only. A bound build's keyboard is named by its PFU serial. Its type and revision come from a unit file in `local/` (the same
//! fields as `local/test-keyboard.json`) with that serial, or else from the connected keyboard's 0x02 reply
//! (read-only). The version is a commit, a tag or a version number (`v<number>` tag); none means the
//! working tree as it is. Another version is checked out into a temporary git worktree under `build/`, with its
//! own copies of the pinned submodules, and built by that version's own build script. Every result is checked: the
//! image must carry the target's serial, type and revision.
//!
//! The main variant of a version with `firmware/VERSION` (1.0.0 on) is the clean-room firmware, built by
//! `firmware/build.sh`; the recovery variant, and main before 1.0.0, are dmk-based (`scripts/build.sh`).

use crate::hfb;
use anyhow::{bail, Context, Result};
use std::path::{Path, PathBuf};
use std::process::Command;

pub struct Unit {
    pub type_number: String,
    pub revision: String,
    pub serial: String,
}

/// Same limits as scripts/build.sh, which writes these into a C header.
pub fn valid_field(s: &str, max: usize) -> bool {
    !s.is_empty() && s.len() <= max && s.bytes().all(|b| b.is_ascii_uppercase() || b.is_ascii_digit() || b == b'-')
}

/// The unit file in `local/` (top level) whose serial is `serial`.
pub fn unit_file(root: &Path, serial: &str) -> Option<PathBuf> {
    let mut found: Vec<PathBuf> = std::fs::read_dir(root.join("local"))
        .ok()?
        .filter_map(|e| e.ok().map(|e| e.path()))
        .filter(|p| p.extension().is_some_and(|x| x == "json"))
        .filter(|p| {
            std::fs::read_to_string(p)
                .ok()
                .and_then(|t| serde_json::from_str::<serde_json::Value>(&t).ok())
                .is_some_and(|v| v["serial"] == serial && v["type_number"].is_string() && v["revision"].is_string())
        })
        .collect();
    found.sort();
    found.into_iter().next()
}

fn git(dir: &Path, args: &[&str]) -> Result<String> {
    let out = Command::new("git").arg("-C").arg(dir).args(args).output().context("running git")?;
    if !out.status.success() {
        bail!("git {}: {}", args.join(" "), String::from_utf8_lossy(&out.stderr).trim());
    }
    Ok(String::from_utf8_lossy(&out.stdout).trim().to_string())
}

/// A commit, a tag, or a version number (tried as given, then as `v<number>`).
fn resolve(root: &Path, version: &str) -> Result<String> {
    for cand in [version.to_string(), format!("v{version}")] {
        if let Ok(sha) = git(root, &["rev-parse", "--verify", "--quiet", &format!("{cand}^{{commit}}")]) {
            return Ok(sha);
        }
    }
    bail!("{version:?} is not a commit, tag or version (v{version}) in this repository")
}

/// The semantic version (`firmware/VERSION`) when `dir`'s main variant is the clean-room firmware.
fn firmware_version(dir: &Path, variant: &str) -> Option<String> {
    if variant != "main" || !dir.join("firmware/build.sh").exists() {
        return None;
    }
    std::fs::read_to_string(dir.join("firmware/VERSION")).ok().map(|v| v.trim().to_string())
}

/// Runs the build script for `variant` in `dir` and returns the `.hfb` it produced. `unit` is the unit file
/// (absent: `local/test-keyboard.json`, which a temporary worktree carries). `bound` false: an unbound build
/// (firmware/ only).
fn run_build(dir: &Path, variant: &str, unit: Option<&Path>, bound: bool) -> Result<PathBuf> {
    let unit_file = unit.map(Path::to_path_buf).unwrap_or_else(|| dir.join("local/test-keyboard.json"));
    let field = |k: &str| {
        std::fs::read_to_string(&unit_file)
            .ok()
            .and_then(|t| serde_json::from_str::<serde_json::Value>(&t).ok())
            .and_then(|v| v[k].as_str().map(str::to_string))
            .with_context(|| format!("unit file without {k}"))
    };
    let mut cmd = Command::new("bash");
    let (script, out) = if !bound {
        if firmware_version(dir, variant).is_none() {
            bail!("only the clean-room firmware (main, firmware/) can be built without a keyboard: give --target");
        }
        cmd.env_remove("IKAROSU_UNIT");
        ("firmware/build.sh", dir.join("firmware/build/ikarosu-fw-main-unbound.hfb"))
    } else if firmware_version(dir, variant).is_some() {
        cmd.env("IKAROSU_UNIT", &unit_file);
        ("firmware/build.sh", dir.join(format!("firmware/build/ikarosu-fw-main-{}-bound.hfb", field("type_number")?)))
    } else if unit.is_some() {
        // scripts/build.sh: a given unit file names the output after the serial; none reads local/test-keyboard.json.
        cmd.env("IKAROSU_UNIT", &unit_file);
        ("scripts/build.sh", dir.join(format!("build/ikarosu-{variant}-{}-jis.hfb", field("serial")?)))
    } else {
        cmd.env_remove("IKAROSU_UNIT");
        ("scripts/build.sh", dir.join(format!("build/ikarosu-{variant}-jis.hfb")))
    };
    std::fs::remove_file(&out).ok();
    let st = cmd
        .arg(dir.join(script))
        .current_dir(dir)
        .env("IKAROSU_VARIANT", variant)
        .status()
        .with_context(|| format!("running {script}"))?;
    if !st.success() {
        bail!("{script} failed ({st})");
    }
    Ok(out)
}

/// A temporary checkout of `sha` with dmk at that commit's pin (from the local submodule stores, so nothing in
/// the repository's own config changes), the vendor file linked and the unit file in place.
///
/// A local clone (objects hardlinked), not a `git worktree`: the build runs in Docker with only the checkout
/// mounted, and dmk stamps its firmware version from the git repository it finds there (`git log`/`rev-parse`
/// from build/dmk walks up to ikarosu's `.git`). A worktree's `.git` is a pointer to a path outside the mount,
/// so its builds would be stamped `<date>-dev` and differ from the same commit built in place.
struct Worktree {
    dir: PathBuf,
}

impl Drop for Worktree {
    fn drop(&mut self) {
        let _ = std::fs::remove_dir_all(&self.dir);
    }
}

fn worktree(root: &Path, sha: &str, unit: Option<&Unit>) -> Result<Worktree> {
    let dir = root.join("build/worktrees").join(&sha[..12]);
    std::fs::remove_dir_all(&dir).ok();
    std::fs::create_dir_all(dir.parent().unwrap())?;
    git(root, &["clone", "--quiet", "--local", "--no-checkout", &root.to_string_lossy(), &dir.to_string_lossy()])?;
    let wt = Worktree { dir };
    if git(&wt.dir, &["checkout", "--quiet", "--detach", sha]).is_err() {
        git(&wt.dir, &["fetch", "--quiet", &root.to_string_lossy(), sha])?;
        git(&wt.dir, &["checkout", "--quiet", "--detach", sha])?;
    }

    // Every submodule this version pins (dmk and its own, firmware/'s FreeRTOS and TinyUSB) that the main
    // checkout has initialized, from the local stores.
    let gitdir = PathBuf::from(git(root, &["rev-parse", "--absolute-git-dir"])?);
    nested(&wt.dir, &gitdir, root)?;

    // The official file for packing, and the unit as `local/test-keyboard.json`, which every version reads.
    let vendor = root.join("vendor");
    if vendor.is_dir() {
        let link = wt.dir.join("vendor");
        std::fs::remove_dir_all(&link).ok();
        std::os::unix::fs::symlink(&vendor, &link)?;
    }
    if let Some(unit) = unit {
        std::fs::create_dir_all(wt.dir.join("local"))?;
        let json = serde_json::json!({
            "note": "Written by `ikarosu build` for this temporary worktree.",
            "type_number": unit.type_number, "revision": unit.revision, "serial": unit.serial,
        });
        std::fs::write(wt.dir.join("local/test-keyboard.json"), serde_json::to_string_pretty(&json)?)?;
    }
    Ok(wt)
}

fn checkout(repo: &Path, sha: &str, url: &str) -> Result<()> {
    if git(repo, &["checkout", "--quiet", sha]).is_err() {
        git(repo, &["fetch", "--quiet", url, sha])
            .and_then(|_| git(repo, &["checkout", "--quiet", sha]))
            .with_context(|| format!("{sha} from {url} isn't available"))?;
    }
    Ok(())
}

/// dmk's own submodules (pico-sdk, and TinyUSB inside it), at the commits `repo` pins: the same set the main
/// checkout `reference` has initialized, each cloned from its local store under `store` (network only if a pin
/// isn't there).
fn nested(repo: &Path, store: &Path, reference: &Path) -> Result<()> {
    let Ok(list) = git(repo, &["config", "-f", ".gitmodules", "--get-regexp", r"^submodule\..*\.path$"]) else {
        return Ok(()); // no .gitmodules
    };
    for line in list.lines() {
        let Some((key, path)) = line.split_once(' ') else { continue };
        let name = &key["submodule.".len()..key.len() - ".path".len()];
        if !reference.join(path).join(".git").exists() {
            continue; // not used by the main checkout either
        }
        let url = git(repo, &["config", "-f", ".gitmodules", &format!("submodule.{name}.url")])?;
        let sha = git(repo, &["ls-tree", "HEAD", path])?;
        let sha = sha.split_whitespace().nth(2).with_context(|| format!("no pin for {path}"))?.to_string();
        let sub_store = store.join("modules").join(name);
        let dir = repo.join(path);
        std::fs::remove_dir_all(&dir).ok();
        let src = if sub_store.is_dir() { sub_store.to_string_lossy().to_string() } else { url.clone() };
        git(repo, &["clone", "--quiet", "--shared", "--no-checkout", &src, &dir.to_string_lossy()])?;
        checkout(&dir, &sha, &url)?;
        nested(&dir, &sub_store, &reference.join(path))?;
    }
    Ok(())
}

/// Builds and returns the path of the checked `.hfb` in `<root>/build/`. `unit` None: an unbound build.
pub fn build(root: &Path, unit: Option<&Unit>, unit_path: Option<&Path>, version: Option<&str>, variant: &str) -> Result<PathBuf> {
    if let Some(unit) = unit {
        if !valid_field(&unit.type_number, 20) || !valid_field(&unit.revision, 4) || !valid_field(&unit.serial, 16) {
            bail!("unit fields must be A-Z, 0-9 and '-' (type ≤ 20, revision ≤ 4, serial ≤ 16)");
        }
    }
    let bound = unit.is_some();
    let who = unit.map(|u| u.serial.clone()).unwrap_or_else(|| "any keyboard (not bound)".to_string());
    let (built, label) = match version {
        None => {
            let head = git(root, &["rev-parse", "HEAD"])?;
            let dirty = !git(root, &["status", "--porcelain", "--untracked-files=no"])?.is_empty();
            // build.sh reads the unit from a file: the one found in local/, or one written for this serial.
            let file = match (unit, unit_path) {
                (None, _) => None,
                (Some(_), Some(p)) => Some(p.to_path_buf()),
                (Some(unit), None) => {
                    let p = root.join("build/units").join(format!("{}.json", unit.serial));
                    std::fs::create_dir_all(p.parent().unwrap())?;
                    let json = serde_json::json!({
                        "note": "Written by `ikarosu build` from the keyboard's 0x02 reply.",
                        "type_number": unit.type_number, "revision": unit.revision, "serial": unit.serial,
                    });
                    std::fs::write(&p, serde_json::to_string_pretty(&json)?)?;
                    Some(p)
                }
            };
            println!("building the working tree ({}{}) for {who}", &head[..12], if dirty { ", with uncommitted changes" } else { "" });
            let out = run_build(root, variant, file.as_deref(), bound)?;
            let semver = firmware_version(root, variant).map(|v| format!("{v}-")).unwrap_or_default();
            (out, format!("{semver}{}{}", &head[..12], if dirty { "-dirty" } else { "" }))
        }
        Some(v) => {
            let sha = resolve(root, v)?;
            println!("building {v} ({}) for {who}", &sha[..12]);
            let wt = worktree(root, &sha, unit)?;
            let out = run_build(&wt.dir, variant, None, bound)?;
            let semver = firmware_version(&wt.dir, variant).map(|v| format!("{v}-")).unwrap_or_default();
            let tag = unit.map(|u| format!("-{}", u.serial)).unwrap_or_default();
            let keep = root.join(format!("build/ikarosu-{variant}-{}{tag}-jis.hfb.tmp", &sha[..12]));
            if out.exists() {
                std::fs::copy(&out, &keep)?;
            }
            drop(wt);
            (keep, format!("{semver}{}", &sha[..12]))
        }
    };
    if !built.exists() {
        if !bound {
            bail!("no .hfb was produced (vendor/HHKB820_FW_JP_A249.hfb missing, or a version before 1.1.0, which \
                   packs only bound images: give --target)");
        }
        bail!("no .hfb was produced (is vendor/HHKB820_FW_JP_A249.hfb in place?)");
    }

    // The image must be bound to this keyboard, or (unbound) carry a blank binding.
    let img = std::fs::read(&built)?;
    let official = std::fs::read(root.join("vendor/HHKB820_FW_JP_A249.hfb"))
        .ok()
        .filter(|o| hfb::sha256_hex(o) == hfb::OFFICIAL_A249_SHA256);
    let c = hfb::check(&img, official.as_deref());
    match (&c.kind, unit) {
        (hfb::Kind::Ikarosu(m), None) if m.is_unbound() => {}
        (hfb::Kind::Ikarosu(_), None) => {
            std::fs::remove_file(&built).ok();
            bail!("the image is bound to a keyboard, but no --target was given");
        }
        (hfb::Kind::Ikarosu(m), Some(unit))
            if m.serial == unit.serial && m.type_number == unit.type_number && m.revision == unit.revision => {}
        (hfb::Kind::Ikarosu(m), Some(_)) => {
            std::fs::remove_file(&built).ok();
            bail!("the image is bound to {} rev {} serial {}, not the target", m.type_number, m.revision, m.serial);
        }
        _ => {
            std::fs::remove_file(&built).ok();
            bail!("the image carries no ikarosu unit binding (a version from before builds were bound to a keyboard?)");
        }
    }
    for e in &c.errors {
        eprintln!("  error:   {e}");
    }
    if !c.errors.is_empty() {
        bail!("the built image failed its checks");
    }
    // Size budget: Bank 2 is 64 KiB (the linker refuses more; checked again here, also for old versions).
    let used = hfb::bank2_used(&img);
    if used > hfb::BANK2_SIZE {
        std::fs::remove_file(&built).ok();
        bail!("Bank 2 overflow: {used} of {} bytes", hfb::BANK2_SIZE);
    }
    let free = hfb::BANK2_SIZE - used;
    println!("Bank 2: {used} of {} bytes used, {free} free", hfb::BANK2_SIZE);
    if free < hfb::BANK2_LOW {
        eprintln!("  warning: less than {} bytes of Bank 2 left", hfb::BANK2_LOW);
    }
    let tag = unit.map(|u| format!("-{}", u.serial)).unwrap_or_default();
    let dest = root.join(format!("build/ikarosu-{variant}-{label}{tag}-jis.hfb"));
    std::fs::rename(&built, &dest)?;
    Ok(dest)
}

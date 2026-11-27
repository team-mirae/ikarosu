//! `ikarosu build`: build one version of ikarosu for one keyboard.
//!
//! The keyboard is named by its PFU serial. Its type and revision come from a unit file in `local/` (the same
//! fields as `local/test-keyboard.json`) with that serial, or else from the connected keyboard's 0x02 reply
//! (read-only). The version is a commit, a tag or a version number (`v<number>` tag); none means the
//! working tree as it is. Another version is checked out into a temporary git worktree under `build/`, with its
//! own copy of the pinned dmk, and built by that version's own `scripts/build.sh`. Every result is checked: the
//! image must carry the target's serial, type and revision.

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

/// The unit file's `stable_only`: a production keyboard that gets stable builds only (docs/stable.md).
pub fn stable_only(root: &Path, serial: &str) -> bool {
    unit_file(root, serial)
        .and_then(|p| std::fs::read_to_string(p).ok())
        .and_then(|t| serde_json::from_str::<serde_json::Value>(&t).ok())
        .is_some_and(|v| v["stable_only"] == true)
}

/// The stable builds (docs/stable.json): (full commit, variant).
pub fn stable_builds(root: &Path) -> Result<Vec<(String, String)>> {
    let p = root.join("docs/stable.json");
    let v: serde_json::Value = serde_json::from_str(&std::fs::read_to_string(&p).with_context(|| format!("reading {}", p.display()))?)?;
    Ok(v["stable"]
        .as_array()
        .into_iter()
        .flatten()
        .filter_map(|e| Some((e["commit"].as_str()?.to_string(), e["variant"].as_str()?.to_string())))
        .collect())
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

fn run_build(dir: &Path, variant: &str, unit: Option<&Path>) -> Result<()> {
    let mut cmd = Command::new("bash");
    cmd.arg(dir.join("scripts/build.sh")).current_dir(dir).env("IKAROSU_VARIANT", variant);
    match unit {
        Some(u) => cmd.env("IKAROSU_UNIT", u),
        None => cmd.env_remove("IKAROSU_UNIT"),
    };
    let st = cmd.status().context("running scripts/build.sh")?;
    if !st.success() {
        bail!("scripts/build.sh failed ({st})");
    }
    Ok(())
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

fn worktree(root: &Path, sha: &str, unit: &Unit) -> Result<Worktree> {
    let dir = root.join("build/worktrees").join(&sha[..12]);
    std::fs::remove_dir_all(&dir).ok();
    std::fs::create_dir_all(dir.parent().unwrap())?;
    git(root, &["clone", "--quiet", "--local", "--no-checkout", &root.to_string_lossy(), &dir.to_string_lossy()])?;
    let wt = Worktree { dir };
    if git(&wt.dir, &["checkout", "--quiet", "--detach", sha]).is_err() {
        git(&wt.dir, &["fetch", "--quiet", &root.to_string_lossy(), sha])?;
        git(&wt.dir, &["checkout", "--quiet", "--detach", sha])?;
    }

    // dmk at this version's pin.
    let pin = git(root, &["ls-tree", sha, "third_party/dmk"])?;
    let pin = pin.split_whitespace().nth(2).context("this version has no third_party/dmk submodule")?.to_string();
    let store = git(root, &["rev-parse", "--git-path", "modules/third_party/dmk"])?;
    let store = root.join(store);
    let dmk = wt.dir.join("third_party/dmk");
    std::fs::remove_dir_all(&dmk).ok();
    let src = if store.is_dir() { store } else { root.join("third_party/dmk") };
    git(root, &["clone", "--quiet", "--shared", "--no-checkout", &src.to_string_lossy(), &dmk.to_string_lossy()])?;
    checkout(&dmk, &pin, "https://github.com/aroum/dmk.git")?;
    nested(&dmk, &src, &root.join("third_party/dmk"))?;

    // The official file for packing, and the unit as `local/test-keyboard.json`, which every version reads.
    let vendor = root.join("vendor");
    if vendor.is_dir() {
        let link = wt.dir.join("vendor");
        std::fs::remove_dir_all(&link).ok();
        std::os::unix::fs::symlink(&vendor, &link)?;
    }
    std::fs::create_dir_all(wt.dir.join("local"))?;
    let json = serde_json::json!({
        "note": "Written by `ikarosu build` for this temporary worktree.",
        "type_number": unit.type_number, "revision": unit.revision, "serial": unit.serial,
    });
    std::fs::write(wt.dir.join("local/test-keyboard.json"), serde_json::to_string_pretty(&json)?)?;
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

/// Builds and returns the path of the checked `.hfb` in `<root>/build/`.
pub fn build(root: &Path, unit: &Unit, unit_path: Option<&Path>, version: Option<&str>, variant: &str) -> Result<PathBuf> {
    if !valid_field(&unit.type_number, 20) || !valid_field(&unit.revision, 4) || !valid_field(&unit.serial, 16) {
        bail!("unit fields must be A-Z, 0-9 and '-' (type ≤ 20, revision ≤ 4, serial ≤ 16)");
    }
    if stable_only(root, &unit.serial) {
        let Some(v) = version else {
            bail!("{} is a production keyboard (stable builds only): pass --version with a commit from docs/stable.md", unit.serial);
        };
        let sha = resolve(root, v)?;
        if !stable_builds(root)?.iter().any(|(c, var)| *c == sha && var == variant) {
            bail!("{} {variant} is not a stable build (docs/stable.md); {} is a production keyboard", &sha[..12], unit.serial);
        }
        if std::env::var_os("IKAROSU_HID_VID").is_some() || std::env::var_os("IKAROSU_HID_PID").is_some() {
            bail!("no USB identity overrides on a production keyboard");
        }
    }
    let (built, label) = match version {
        None => {
            let head = git(root, &["rev-parse", "HEAD"])?;
            let dirty = !git(root, &["status", "--porcelain", "--untracked-files=no"])?.is_empty();
            // build.sh reads the unit from a file: the one found in local/, or one written for this serial.
            let file = match unit_path {
                Some(p) => p.to_path_buf(),
                None => {
                    let p = root.join("build/units").join(format!("{}.json", unit.serial));
                    std::fs::create_dir_all(p.parent().unwrap())?;
                    let json = serde_json::json!({
                        "note": "Written by `ikarosu build` from the keyboard's 0x02 reply.",
                        "type_number": unit.type_number, "revision": unit.revision, "serial": unit.serial,
                    });
                    std::fs::write(&p, serde_json::to_string_pretty(&json)?)?;
                    p
                }
            };
            println!("building the working tree ({}{}) for {}", &head[..12], if dirty { ", with uncommitted changes" } else { "" }, unit.serial);
            run_build(root, variant, Some(&file))?;
            let out = root.join(format!("build/ikarosu-{variant}-{}-jis.hfb", unit.serial));
            (out, format!("{}{}", &head[..12], if dirty { "-dirty" } else { "" }))
        }
        Some(v) => {
            let sha = resolve(root, v)?;
            println!("building {v} ({}) for {}", &sha[..12], unit.serial);
            let wt = worktree(root, &sha, unit)?;
            run_build(&wt.dir, variant, None)?;
            let out = wt.dir.join(format!("build/ikarosu-{variant}-jis.hfb"));
            let keep = root.join(format!("build/ikarosu-{variant}-{}-{}-jis.hfb.tmp", &sha[..12], unit.serial));
            if out.exists() {
                std::fs::copy(&out, &keep)?;
            }
            drop(wt);
            (keep, sha[..12].to_string())
        }
    };
    if !built.exists() {
        bail!("no .hfb was produced (is vendor/HHKB820_FW_JP_A249.hfb in place?)");
    }

    // The image must be bound to this keyboard.
    let img = std::fs::read(&built)?;
    let official = std::fs::read(root.join("vendor/HHKB820_FW_JP_A249.hfb"))
        .ok()
        .filter(|o| hfb::sha256_hex(o) == hfb::OFFICIAL_A249_SHA256);
    let c = hfb::check(&img, official.as_deref());
    match &c.kind {
        hfb::Kind::Ikarosu(m) if m.serial == unit.serial && m.type_number == unit.type_number && m.revision == unit.revision => {}
        hfb::Kind::Ikarosu(m) => {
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
    let dest = root.join(format!("build/ikarosu-{variant}-{label}-{}-jis.hfb", unit.serial));
    std::fs::rename(&built, &dest)?;
    Ok(dest)
}

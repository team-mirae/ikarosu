# Releases and build policy

## Official builds

An official build is a tagged release of the clean-room firmware in `firmware/`: a version in `firmware/VERSION`,
committed and tagged `v<version>`. The image's identity string carries the version and the commit
(`IKAROSU|AHJX01|1.0.0-d19c186|END`), and PFU's keymap tool shows the version on its splash.
[stable.json](stable.json) lists the releases.

| Version | Tag | Commit | Date |
|---|---|---|---|
| 1.0.0 | `v1.0.0` | `d19c186` | 2026-12-02 |

Build a release for one keyboard (any of the user's keyboards, with the user's OK; [cli.md](cli.md)):

```sh
ikarosu build --target <serial> --version 1.0.0
```

`--version` takes a version number (tried as given, then as the `v<version>` tag), a tag or a commit, checks it out
into a temporary worktree and builds it with that version's own build script; without `--version` the working
tree is built as it is. Every install is logged in [hardware-log.md](hardware-log.md).

To release: bump `firmware/VERSION`, commit, tag `v<version>`, and add the release to the table above and to
`stable.json`.

## Policy (user decision, 2026-12-02)

- **Official builds are `firmware/` only, from 1.0.0 on.** They drop the dmk-based ancestry. The old dmk-based
  feature build (`IKAROSU_VARIANT=main scripts/build.sh`) is no longer an official build. `ikarosu build` still
  builds main of versions before 1.0.0 with `scripts/build.sh`.
- **The recovery image stays dmk-based** (`scripts/build.sh`, `third_party/dmk`, `patches/`, `recovery/`;
  [recovery-image.md](recovery-image.md)), unless a hardware cause forces a change: for example a new revision of
  the HHKB model under the same SKU that would push the recovery image over the RAM or Bank 2 size limit
  ([optimization.md](optimization.md)).
- **Host-side support for dmk-based builds continues** (remap app, `ikarosu` CLI, `tools/`), unless it causes a
  critical security issue. `ikarosu flash` and `ikarosu check` recognise an ikarosu image by its unit manifest
  (`IKAROSU-MANIFEST`, `cli/src/hfb.rs`), which both the dmk-based images and `firmware/` embed.

There are no test or production keyboard rules and no stable-only check: `ikarosu build` and `ikarosu flash` do
not read `stable.json`, and a unit file's `stable_only` field is ignored.

## History

The dmk-based "stable builds" before 1.0.0 (`667d968`, `526aec1`, `2d29571`) and the dropped test/production
rules are recorded in [archived-docs/20261202/stable.md](../archived-docs/20261202/stable.md) and the
[hardware log](hardware-log.md).

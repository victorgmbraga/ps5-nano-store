# Third-Party Licenses & Notices

This repository (`ps5-nano-store`) is licensed under the **GNU General Public License v3.0** (`GPL-3.0`); see [LICENSE](LICENSE).

Build profiles under `profiles/*.json` download pinned, unmodified upstream ELF payloads at build time and bundle them as standalone executables inside the generated installer ELFs (each spawned in its own separate process via `elfldr_spawn()`). Below are the licenses, copyright notices, and corresponding source locations for all third-party components used by this project.

## Submodules, Libraries & Runtime Components

| Component | Upstream Repository | License | Notes |
|---|---|---|---|
| **ps5-nano-loader** (predecessor) | [victorgmbraga/ps5-nano-loader](https://github.com/victorgmbraga/ps5-nano-loader) | `GPL-3.0` | Predecessor repository superseded by `ps5-nano-store` |
| **ps5-webkit-autoloader** (original upstream base) | [itsPLK/ps5-webkit-autoloader](https://github.com/itsPLK/ps5-webkit-autoloader) | `GPL-3.0` | Original base installer & repository |
| **ps5-webkit-remote-loader** | [itsPLK/ps5-webkit-remote-loader](https://github.com/itsPLK/ps5-webkit-remote-loader) | `MIT` | `Copyright (c) 2026 itsPLK` |
| **Wobkot** (vendored in remote-loader) | [ufm42/wobkot](https://github.com/ufm42/wobkot) | `MIT` | `Copyright (c) 2026 ufm42` |
| **ps5-elfldr** | [ps5-payload-dev/elfldr](https://github.com/ps5-payload-dev/elfldr) | `GPL-3.0` | `Copyright (C) 2024 John Törnblom` |
| **ps5-payload-sdk** | [ps5-payload-dev/sdk](https://github.com/ps5-payload-dev/sdk) | `GPL-3.0` | Toolchain, CRT & libraries (including GNU `libmicrohttpd`, `LGPL-2.1-or-later`) |
| **Relapse-RDR2-Fix** (reference) | [skimasklover/Relapse-RDR2-Fix](https://github.com/skimasklover/Relapse-RDR2-Fix) | `GPL-3.0-or-later` | Independent diagnosis of the `SceShellCore` `SERVICE_ID_ADDCONT_ADD_*` whitespace exception referenced by `launcher/shellcore_guard.c` |
| **ps5-syslang** (reference) | [owendswang/ps5-syslang](https://github.com/owendswang/ps5-syslang) | `GPL-3.0-or-later` | Preserved-context `xsave64`/`xrstor64` thread bootstrap pattern referenced by `launcher/shellui_hide_boot.S` |
| **SQLite** (amalgamation `3.46.1`, downloaded on demand) | [sqlite.org](https://www.sqlite.org/) | `Public Domain` | Embedded SQLite engine linked into installers for surgical per-origin AppCache cleanup (`src/webkit_cleaner.c`) and optional homescreen placement (`src/home_placement.c`) |
| **Mbed TLS** (`3.6.0`, statically linked into Nano Store) | [Mbed-TLS/mbedtls](https://github.com/Mbed-TLS/mbedtls) | `Apache-2.0 OR GPL-2.0-or-later` | TLS backend used by `nano-store_v*.elf` for verified HTTPS requests |
| **libcurl** (`8.18.0`, statically linked into Nano Store) | [curl/curl](https://github.com/curl/curl) | `curl` (MIT-like) | `Copyright (c) 1996 - 2026, Daniel Stenberg, <daniel@haxx.se>, and many contributors` — HTTPS client in `nano-store_v*.elf` |
| **Mozilla CA certificate bundle** (`cacert.pem`, embedded in Nano Store) | [curl.se/ca/cacert.pem](https://curl.se/docs/caextract.html) | `MPL-2.0` | Root CA store extracted from Mozilla NSS for verifying GitHub HTTPS certificates |
| **ps5-payload-manager** (reference) | [itsPLK/ps5-payload-manager](https://github.com/itsPLK/ps5-payload-manager) | `GPL-3.0` | Reference for PS5 `libcurl` + `mbedTLS` cross-compilation and `sceNetCtlGetInfo` DNS fallback |
| **puff** (`inflate.c` / `inflate.h`, via `ps5-webkit-remote-loader`) | Mark Adler (`zlib` contrib) | `zlib` | `Copyright (C) 2002-2013 Mark Adler` — raw-DEFLATE decompression used by launcher payload inflation and `store/zip_extract.c` |
| **ps5-web-browser-fullscreen** (`v0.1b`, embedded compressed in Nano Store) | [owendswang/ps5-web-browser-fullscreen](https://github.com/owendswang/ps5-web-browser-fullscreen) | `GPL-3.0-or-later` | RAM-only 1920×1080 PS5 web browser fullscreen helper spawned in a separate process by `nano-store_v*.elf` on startup (includes MIT-licensed Hermes opcode metadata) |

## Embedded Profile Payloads (Downloaded at Build Time)

> Note: `kstuff-ng`, `ShadowMountPlus`, and `nanoDNS` (the unified `WKKS00001` **Nano JB** shortcut) are built and published in the companion repository [victorgmbraga/ps5-nano-jb](https://github.com/victorgmbraga/ps5-nano-jb) (see its `THIRD_PARTY_NOTICES.md`). **Nano Store** downloads that verified release ELF directly from `victorgmbraga/ps5-nano-jb`.

### `ps5-linux` (`profiles/ps5-linux.json`)
- **Upstream & Corresponding Source:** [VivaLaVent/ps5-bazzite-deck](https://github.com/VivaLaVent/ps5-bazzite-deck) (`loader/`, building [ps5-linux/ps5-linux-loader](https://github.com/ps5-linux/ps5-linux-loader) `14276a7` with `0BSD`-licensed patches)
- **License:** `GPL-3.0`

### `elfldr` (`profiles/elfldr.json`)
- **Upstream & Corresponding Source:** [ps5-payload-dev/elfldr](https://github.com/ps5-payload-dev/elfldr) (pinned tag in `profiles/elfldr.json`)
- **License:** `GPL-3.0-or-later`

### `ftpsrv` (`profiles/ftpsrv.json`)
- **Upstream & Corresponding Source:** [ps5-payload-dev/ftpsrv](https://github.com/ps5-payload-dev/ftpsrv) (pinned tag in `profiles/ftpsrv.json`)
- **License:** `GPL-3.0-or-later`

### `websrv` (`profiles/websrv.json`)
- **Upstream & Corresponding Source:** [ps5-payload-dev/websrv](https://github.com/ps5-payload-dev/websrv) (pinned tag in `profiles/websrv.json`)
- **License:** `GPL-3.0-or-later` (with `MIT`-licensed frontend assets)

### `ps5-smbd` (`profiles/ps5-smbd.json`)
- **Upstream & Corresponding Source:** [Marice/ps5-smbd](https://github.com/Marice/ps5-smbd) (pinned tag in `profiles/ps5-smbd.json`)
- **License:** `GPL-3.0` (statically links `libsmb2` under `LGPL-2.1-or-later` and `libdcerpc` under `BSD-2-Clause`, Copyright (C) 2018 Ronnie Sahlberg)

### `web-file-manager` (`profiles/web-file-manager.json`)
- **Upstream & Corresponding Source:** [owendswang/ps5-web-file-manager](https://github.com/owendswang/ps5-web-file-manager) (pinned tag in `profiles/web-file-manager.json`)
- **License:** `GPL-3.0-or-later` (bundles third-party libraries including GNU `libmicrohttpd` / `libsmb2` under `LGPL-2.1-or-later`, `NTFS-3G` under `GPL-2.0-or-later`, `curl` under the curl license — Copyright (c) 1996–2026 Daniel Stenberg and contributors, `yxml` under `MIT` — Copyright (c) 2013–2014 Yoran Heling, and Hermes bytecode metadata under `MIT` — Copyright (c) Meta Platforms, Inc. and affiliates; full permission notices are reproduced in the upstream repository)

### `ps5save` (`profiles/ps5save.json`)
- **Upstream & Corresponding Source:** [heni0xyz/PS5Save](https://github.com/heni0xyz/PS5Save) (pinned tag in `profiles/ps5save.json`)
- **License:** `GPL-3.0-or-later`

### `pkg-manager` (`profiles/pkg-manager.json`)
- **Upstream & Corresponding Source:** [itsPLK/ps5-pkg-manager](https://github.com/itsPLK/ps5-pkg-manager) (pinned tag in `profiles/pkg-manager.json`)
- **License:** `GPL-3.0`

### `garlic-savemgr` (`profiles/garlic-savemgr.json`)
- **Upstream & Corresponding Source:** [earthonion/garlic-savemgr](https://github.com/earthonion/garlic-savemgr) (pinned tag in `profiles/garlic-savemgr.json`)
- **License:** `GPL-3.0`

### `prefbar` (`profiles/prefbar.json`)
- **Upstream & Corresponding Source:** [X1NONs/PrefBar](https://github.com/X1NONs/PrefBar) (pinned tag in `profiles/prefbar.json`)
- **License:** `GPL-3.0-or-later`

### `cheatrunner` (`profiles/cheatrunner.json`)
- **Upstream & Corresponding Source:** [notmaj0r/CheatRunner](https://github.com/notmaj0r/CheatRunner) (pinned tag in `profiles/cheatrunner.json`)
- **License:** `GPL-3.0`

### `ps5-app-dumper` (`profiles/ps5-app-dumper.json`)
- **Upstream & Corresponding Source:** [EchoStretch/ps5-app-dumper](https://github.com/EchoStretch/ps5-app-dumper) (pinned tag in `profiles/ps5-app-dumper.json`)
- **License:** `GPL-3.0-or-later`

### `ps4mount` (`profiles/ps4mount.json`)
- **Upstream & Corresponding Source:** [gasb07/ps4mount](https://github.com/gasb07/ps4mount) (pinned tag in `profiles/ps4mount.json`)
- **License:** `GPL-3.0`

### `disk-space-analyzer` (`profiles/disk-space-analyzer.json`)
- **Upstream & Corresponding Source:** [igorwojda/ps5-disk-space-analyzer](https://github.com/igorwojda/ps5-disk-space-analyzer) (pinned tag in `profiles/disk-space-analyzer.json`)
- **License:** `GPL-3.0`

### `date-time-sync` (`profiles/date-time-sync.json`)
- **Upstream & Corresponding Source:** [kerrdec97/ps5-date-time-sync](https://github.com/kerrdec97/ps5-date-time-sync) (pinned tag in `profiles/date-time-sync.json`)
- **License:** See upstream repository (bundled unmodified as an independent executable aggregate spawned in a separate OS process)

### `ps5upload` (`profiles/ps5upload.json`)
- **Upstream & Corresponding Source:** [phantomptr/ps5upload](https://github.com/phantomptr/ps5upload) (pinned tag in `profiles/ps5upload.json`)
- **License:** `GPL-3.0`

### `nexovr` (`profiles/nexovr.json`)
- **Upstream & Corresponding Source:** [Lilpez/NexoVR](https://github.com/Lilpez/NexoVR) (pinned tag in `profiles/nexovr.json`; `NexoVR-PS5.elf` bundled unmodified as an independent executable spawned in a separate OS process)
- **License:** `GPL-3.0-or-later` with GPL section 7 additional attribution and naming terms (`Copyright (C) 2026 LPZ`; see upstream `NOTICE.md`, `CREDITS.md`, and `THIRD_PARTY_NOTICES.md`)

### `pswloader` (`profiles/pswloader.json`) — Noncommercial Notice
- **Upstream:** [mr-Native/PSWloader](https://github.com/mr-Native/PSWloader) (pinned tag in `profiles/pswloader.json`)
- **License:** **`PolyForm-Noncommercial-1.0.0`** — <https://polyformproject.org/licenses/noncommercial/1.0.0>
- **Required Notice (verbatim):**

```text
Required Notice: Copyright (c) 2026, the authors of PSWloader (https://github.com/mr-Native/PSWloader)
```

> **Note:** `PSWloader.elf` is **not** licensed under GPL-3.0 and is restricted to **noncommercial use** under the PolyForm Noncommercial License 1.0.0. In the compiled `nano-store-pswloader_*.elf` release binary, `PSWloader.elf` is bundled unmodified as an independent executable aggregate spawned in a separate OS process, separate from the GPL-3.0 installer and launcher components.

## Native PS5 Homebrew Packages (Downloaded Directly by Nano Store)

### `prosperostore` (`profiles/prosperostore.json`)
- **Upstream & Corresponding Source:** [darkxex/ProsperoStore](https://github.com/darkxex/ProsperoStore) (pinned tag and SHA-256 in `profiles/prosperostore.json`, downloaded directly from upstream GitHub Releases and extracted to `/data/homebrew/PPSA99000`)
- **License:** `GPL-3.0`

## Trademarks

- **PlayStation** and **PS5** are registered trademarks of Sony Interactive Entertainment Inc. All profile SVG icons under `assets/` are original artwork created for this repository.

# Changelog

## Unreleased

* **Larger Store app tiles (1 fewer column):** Increased the Store catalog grid minimum card width (`290px` → `345px`, gap `14px` → `16px`) and proportionally scaled card padding, typography, and icons (`56px` → `64px`) in `frontend/store/index.html` so the Store renders 1 column fewer across 1080p/1600p/1440p/1280p displays, with keyboard/focus accessibility, clean exit poll teardown, and deduplicated job/flash banners.
* **Codebase hardening, bug fixes & optimizations:**
  * Fixed `tools/check_updates.py` trying to downgrade apps pinned to GitHub prereleases without a prerelease tag suffix (e.g. `websrv` `v0.35` → `v0.34`), added a general no-downgrade guard, and added gzip + retry support to `tools/apply_updates.py` asset downloads.
  * Replaced the stale 10-entry offline Title ID list in `store/http_server.c` with a dynamic local scanner (`manager_scan_local_installed()` in `store/installed_scan.c`) covering all managed shortcuts and `/data/homebrew` packages while ignoring retail titles.
  * Hardened `store/manifest_parse.c` (reject `MANAGER_PORT` collisions, URL path traversal/query/fragment chars, and multi-segment release tags), `store/zip_extract.c` (reject Stored entries with mismatched compressed/uncompressed sizes, plus a 256-entry CRC-32 lookup table), `store/net_client.c` (discard 3xx redirect response bodies), `store/http_server.c` (safe POST overflow check, leading whitespace trim on `icons.json`, and graceful worker idle wait before `curl_global_cleanup()`), `store/dns_fallback_ps5.c` (atomic TXID counter and skip IPv4 UDP lookup on `AF_INET6` hints), and `store/ps5_exec.c` (unified `spawn_and_wait_elf()` with proper post-`SIGKILL` reaping).
  * Optimized `store/sha256.c` with direct 64-byte block hashing and a 64 KiB file read buffer.
  * Hardened installer helpers: bounds-checked `kinfo_proc` iteration in `src/main.c`, guarded `MHD_create_response_from_buffer` NULL checks and concurrent `/install` races in `src/http_server.c`, and fixed high-bit PS5 user ID rejection (`user_id == 0 || user_id == -1`) in `src/webkit_cleaner.c`.
  * Completed a comprehensive multi-pass hardening audit across the Store backend, installer/launcher hooks, Store & installer frontends, Python/shell build tooling, and GitHub Actions workflows:
    * **Store backend (`store/`):** Dynamic `StrBuf` growth with overflow check for `/api/status`, `409 Conflict` guards on `/api/exit` and `/api/refresh` during active jobs/shutdown, full RFC 8259 UTF-16 surrogate pair decoding, exact-length checks on ID/URL/SHA-256 fields, UTF-8-safe JSON escaping, `NPXS*` system Title ID rejection, atomic `nano_meta.txt` writes, redirect-safe progress reporting and `O_EXCL|O_NOFOLLOW` temp downloads, stricter ZIP verification (Unix special modes, LFH vs. CD method match, exact `puff()` consumption), TOCTOU-safe `fstat` ELF loading, and deferred `manager_http_start_refresh()` until `MHD_start_daemon()` succeeds.
    * **Installer & RAM hooks (`src/`, `launcher/`, `include/`):** Fixed existing-mapping remote header lookup in `launcher/shellui_hide.c`, added SQL-injection validation to `wkal_sh_rewrite_where_u16()`, rejected `NPXS*` and symlinked roots in `src/app_suppress.c`, guarded missing `tbl_concepticoninfo_*` tables and preserved file ownership in `src/home_placement.c`, protected active `ApplicationCache.db*` files in `src/webkit_cleaner.c`, and added `sysctl` headroom and exact `puff()` size checks.
    * **Frontend (`frontend/`):** Preserved PS5 controller focus across 4-second `/api/status` polls via DOM-diffed updates, hardened dynamic SVG icon validation and HTTP status checks in `frontend/store/index.html`, fixed `NaN` firmware bypass in `frontend/pointer/index.html`, guarded duplicate `/exit` beacons in `frontend/installer-page/index.html`, and aborted timed-out probes in `frontend/autoloader/app.js`.
    * **Tooling, build & CI (`tools/`, `Makefile`, `build_release.sh`, `.github/workflows/`):** Eliminated parallel `make -j` multi-target races for SQLite and Store assets, added Podman auto-detection and `homebrew_zip` guards to `build_release.sh`, enforced HTTPS-only redirects and ZIP/schema parity across `tools/profile_config.py`, `tools/apply_updates.py`, `tools/download_deps.sh`, and `tools/catalog_plan.py`, hardened CI workflows with timeouts, shell syntax checks, and earlier dependency caching, and expanded host unit tests (including headless DOM tests and ASan/UBSan + `-Wall -Wextra -Werror` coverage).

## v8

* **Streamlined top-bar Store UI, no in-app uninstall, and stay-closed post-install flow:** Removed app uninstallation from **Nano Store** (UI cards, offline mode, and `/api/uninstall` backend route, since apps can be deleted directly from the PS5 homescreen), moved all action buttons (**Install Selected**, **Update Installed**, **Reinstall All**) into the top bar and removed the bottom action bar, and kept **Nano Store** closed after installations and updates (closing after `homebrew_zip` installs as well, and stopping the old daemon cleanly after a `nano-store` self-update so the next launch loads the new version).

## v7

* **Maximized fullscreen Store UI & installed-first ordering:** Embedded `owendswang/ps5-web-browser-fullscreen` (`v0.1b`, raw-DEFLATE compressed and SHA-256 verified at build time) inside `nano-store_v*.elf` and executed it best-effort on startup before opening the PS5 browser so **Nano Store** launches maximized (`1920×1080`), expanded `.shell` in `frontend/store/index.html` to full viewport width, and stably sorted installed apps before non-installed apps in the catalog grid.

## v6

* **Native PS5 homebrew ZIP package support & ProsperoStore (`PPSA99000`):** Extended `profiles/*.json`, `manifest.json` (via a backward-compatible top-level `packages` array so older Store clients continue working seamlessly), `tools/catalog_plan.py`, `tools/check_updates.py`, `tools/apply_updates.py`, and **Nano Store** (`store/zip_extract.c`, `store/manifest_parse.c`, `store/installed_scan.c`, `store/http_server.c`, `store/ps5_exec.c`) to install, update, and uninstall native PS5 homebrew archives directly into `/data/homebrew/<TITLE_ID>` (`0777`, atomic staging swap, CRC-32 + SHA-256 verification, no browser restart needed). Added **ProsperoStore** (`prosperostore`, `darkxex/ProsperoStore` `v1.000.124`, `PPSA99000`) with a custom SVG icon (`assets/prosperostore-icon.svg`).

## v5

* **Unified flat Store catalog:** Merged **Nano JB** (`WKKS00001`) into the same single grid as all other apps in **Nano Store** (`frontend/store/index.html`) without separate category headers, with unified **Select All** / **Clear Selection** and automatic Title ID conflict protection.
* **In-place PS5 HomeUI reload (no reboot needed):** Added a dedicated pure HomeUI reload helper (`wkal_shellui_reload_home()` in `launcher/shellui_hide.c` + `wkal_home_clear_query_cache()` in `src/home_placement.c`) and wired it into **Nano Store** (`manager_reload_homescreen()` in `store/ps5_exec.c` and `store/http_server.c`). After installing, updating, or uninstalling shortcuts, **Nano Store** clears `NPXS40002`'s stale AsyncStorage query cache and invokes `ReactApplicationSceneManager.ReloadApp("NPXS40002")` in place (reusing an existing `shellui_hide` stub when present or mapping/unmapping temporarily), falling back gracefully to a reboot notice only if reload is unavailable.
* **Developer credits on every app:** Added optional `author` metadata across `tools/profile_config.py`, `tools/gen_release_manifest.py` (`manifest.json`), `tools/catalog_plan.py`, `store/manifest_parse.c`, `store/http_server.c`, `frontend/store/index.html`, and `README.md` so every app card displays `by <developer>` (with built-in fallback for older manifests and `ps5-nano-jb`).
* **Automated upstream update PR workflow:** Added `tools/apply_updates.py` (with 64-bit x86_64 ELF + SHA-256 verification, prerelease filtering in `tools/check_updates.py`, and automatic `profiles/*.json` + `README.md` updates) and upgraded `.github/workflows/check-updates.yml` to run daily and open/update a verified Pull Request on `auto/catalog-updates` whose merge triggers `catalog.yml` automatically.

## Catalog Updates (rolling `catalog` release — no Store binary bump required)

* Updated **PSWloader** (`v1.4.1` → `v1.4.12`), **PS5Upload** (`v14.0.1` → `v14.0.2`), **PrefBar** (`v0.4.0` → `v0.4.1`), and **Garlic Save Manager** (`v2.0.8` → `v2.0.8-sdk-src`).
* Added **PS5Upload** (`ps5upload`, `WKUP00001`, `:18201`, AVA1 `:9120`, Minion Web UI `:9180`, suppresses `PSUP00001`) by **PhantomPtr** (`phantomptr/ps5upload` `v14.0.1`) with a custom SVG icon (`assets/ps5upload-icon.svg`).
* Updated **PSWloader** (`pswloader`, `WKPW00001`) from `v1.4` to `v1.4.1` (same `r6.2.58` loader revision with updated version labels; the upstream MediaTek Wi-Fi and health-check fixes ship in its Windows-side Updater).
* Updated **PSWloader** (`pswloader`, `WKPW00001`) from `v1.4-PRE3.1` to `v1.4` (PS5 Pro support, NAGi 39v10 GPU driver stack, redesigned Dashboard UI, and display/hardware improvements).
* Added 8 curated utility apps to the rolling `catalog` release with custom SVG icons (loaded dynamically by **Nano Store `v3`** via `icons.json`) and automatic Web UI routing / duplicate shortcut suppression:
  * **PKG Manager** (`pkg-manager`, `WKPK00001`, `:18192`, Web UI `:8844`, suppresses `PKGM00001`)
  * **Garlic Save Manager** (`garlic-savemgr`, `WKGS00001`, `:18193`, Web UI `:8082`)
  * **PrefBar** (`prefbar`, `WKPB00001`, `:18194`, Web UI `:8998`, suppresses `PREF00001`)
  * **CheatRunner** (`cheatrunner`, `WKCR00001`, `:18195`, Web UI `:9999`, suppresses `CHTR09999`)
  * **App Dumper** (`ps5-app-dumper`, `WKAD00001`, `:18196`, Web UI `:8081`, suppresses `APDU00001`)
  * **PS4Mount** (`ps4mount`, `WKPM00001`, `:18197`, Web UI `:8770`, suppresses `PMNT00001`)
  * **Disk Space Analyzer** (`disk-space-analyzer`, `WKDA00001`, `:18198`, Web UI `:8833`, suppresses `DSAN00002`)
  * **Date & Time Sync** (`date-time-sync`, `WKDT00001`, `:18200`, one-shot NTP clock sync)

## v3

* **Decoupled per-app catalog (`catalog` release):** Utility shortcuts (`elfldr`, `ftpsrv`, `websrv`, `ps5-smbd`, `web-file-manager`, `ps5save`, `pswloader`, `ps5-linux`) now track their own upstream versions independently in the rolling `catalog` GitHub release (`nano-store-<id>_v<app_ver>.elf`, `manifest.json`, and `icons.json`). Adding or updating a utility app only rebuilds that app via `.github/workflows/catalog.yml` without cutting a new **Nano Store** release.
* **Dynamic catalog icons (`icons.json` / `GET /api/icons`):** **Nano Store** fetches `catalog/icons.json` alongside `catalog/manifest.json` and merges SVG icons dynamically in the browser UI (`<img src="data:image/svg+xml;...">`), allowing brand-new apps to be added to the catalog with custom artwork without updating the Store binary.
* **Engine-rebuild detection (`sha256` in `nano_meta.txt`):** `store/installed_scan.c` now persists each installed ELF's SHA-256 in `nano_meta.txt` and compares it against the catalog manifest so shared installer/launcher engine rebuilds are still offered as updates even when an app's upstream version string is unchanged.
* **Selective Store & engine releases:** `.github/workflows/release.yml` and `.github/workflows/build-release.yml` now only trigger on Store/engine changes, rebuilding only `nano-store_v<N>.elf` + `nano-store-shortcut_v<N>.elf` on Store-only updates and rebuilding catalog ELFs automatically when shared engine code changes (while keeping `manifest.json` attached to `v<N>` so `v1`/`v2` clients upgrade smoothly to `v3`).

## v2

* Updated **Nano Store** UI (`frontend/store/index.html`) and icon mapping (`tools/gen_store_assets.py`) for the unified **Nano JB** profile (`nano-jb`, `kstuff-ng + ShadowMountPlus + nanoDNS`) published by `victorgmbraga/ps5-nano-jb`, rendering a clean single-card Games-tab section while retaining multi-variant support if ever needed.
* Extended `store/installed_scan.c` (`manager_profile_needs_update()`) to detect profile-ID migrations as well as repository mismatches so retired `kstuff-ng` / `kstuff-shadowmount` / `kstuff-shadowmount-nanodns` and legacy `nano-manager` installs migrate cleanly in one click.

## v1

* Initial independent release of **PS5 Nano Store** (`victorgmbraga/ps5-nano-store`), successor to [ps5-nano-loader](https://github.com/victorgmbraga/ps5-nano-loader) (originally derived from [itsPLK/ps5-webkit-autoloader](https://github.com/itsPLK/ps5-webkit-autoloader)).
* Rebranded **Nano Manager** into **Nano Store** (`WKMG00001`, AppCache port `18191`, Web UI on `127.0.0.1:18199`) with a new storefront icon (`assets/nano-store-icon.svg`), standalone runner ELF (`nano-store_v1.elf`), and permanent homescreen shortcut installer (`nano-store-shortcut_v1.elf`).
* Preserved `WKMG00001` / `:18191` and added automatic repository-migration detection in `store/installed_scan.c` plus legacy marker compatibility in `src/app_suppress.c` so existing `ps5-nano-loader` / **Nano Manager** installations migrate cleanly without duplicating homescreen icons.
* Federated online catalog fetches and merges `manifest.json` from both **[ps5-nano-jb](https://github.com/victorgmbraga/ps5-nano-jb)** (`WKKS00001` jailbreak variants) and **`ps5-nano-store`** (Media-tab utility shortcuts: `pswloader`, `ps5-linux`, `elfldr`, `ftpsrv`, `websrv`, `ps5-smbd`, `web-file-manager`, `ps5save`, `nano-store`).
* Includes the hardened loopback HTTP installer, surgical per-origin SQLite WebKit AppCache cleaner (`src/webkit_cleaner.c`), `SceNKWebProcess` exit synchronization (`src/browser_close.c`), `SceShellCore` RAM crash guard, duplicate upstream shortcut suppression (`FMGR88888` / `FAKE00000`), and verified HTTPS (`libcurl` + `mbedTLS` + Mozilla CA bundle) with kernel-first UDP DNS fallback.

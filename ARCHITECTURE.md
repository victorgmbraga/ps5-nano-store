# PS5 Nano Store architecture

This repository provides **PS5 Nano Store** — an on-console online catalog,
installer, batch updater, and uninstaller — together with a curated set of
offline PS5 homescreen WebKit payload launchers built on
`third_party/ps5-webkit-remote-loader`. Remote-loader owns WebKit, the Wobkot
firmware implementation, native-call ROP, Relapse, and the payload runtime, as
well as shared native installer helpers. This repository provides
`include/installer_config.h` for its app name, title ID, assets and log prefix.
Remote-loader has no dependency on this repository.

## Runtime

`tools/build_modular_page.py` stages only the minimal modular frontend
directory (`index.html`, `style.css`, `app.js`, `src/wobkot_bootstrap.js`,
`src/wobkot_adapter.js`, `src/utils/int64.js`, `vendor/wobkot/`, and `shared/`),
omitting remote-loader's `site.js`, `loader.js`, `standalone.js`, `net.js`, and
`payloads/` layers. The homescreen build embeds `<profile>-launcher.elf` and
`kexp*.bin` in `shared/` (default: `nano-store-launcher.elf`).
The entry page (`index.html`) is lightweight (~0.9 KB), while all scripts, Wobkot
firmware data, and binaries are pre-cached individually via HTML5 AppCache
(`cache.appcache`) and requested via standard relative URLs. This keeps the
JavaScript heap virtually empty when Wobkot starts, avoiding Out-Of-Memory (OOM)
crashes on the PS5.

The homescreen page runs `frontend/autoloader/app.js` directly:

1. `app.js` silences `window.writeLog` and `window.alert`. For profiles with a
   configured `web_ui` (**Nano Store** `:18199`, **File Manager** `:8888`,
   **Web Server** `:8080`), it first runs a fast loopback probe
   (`fetch(probeUrl, { mode: 'no-cors' })`, whitelisted via the profile's
   loopback origin in `cache.appcache` `NETWORK:`). If the daemon's HTTP server
   is already listening in the current boot, `app.js` redirects immediately via
   `location.replace(webUiUrl)` without initializing Wobkot or running Relapse.
2. Otherwise it initializes Wobkot userland via `window.wobkot.initialize()`.
3. `isJailbroken(chain)` probes if the process already has root privileges
   (`uid 0` via `syscall(24)`). If already jailbroken, it skips the kernel
   exploit and triggers `window.close()`.
4. Otherwise it calls `await window.wobkot.runRelapse()` directly.
   The exploit's kexp stage loads the ELF configured as `ELFLDR_ELF` and runs
   its entry in a fresh process.
5. `ELFLDR_ELF` is `shared/<profile>-launcher.elf`. Its `bootstrap.elf` runs
   briefly inside `SceRedisServer`, spawns a disposable `runner.elf` process
   (`wkal-runner.elf`), and restores `SceRedisServer` privileges immediately.
   `runner.elf` closes the WebKit browser first via `libSceShellUIUtil.sprx`
   (`pshomeui:navigateToHome?bootCondition=psButton`), applies the
   signature-based `SceShellCore` service-ID whitespace guard in RAM, waits
   briefly for WebKit/kernel memory pressure to settle, applies any configured
   `suppress_app_ids` blocker files (`src/app_suppress.c`) so unmodified
   upstream daemons (`FMGR88888` from `web-file-manager`, `FAKE00000` from
   `websrv`) cannot create a duplicate homescreen shortcut, and then executes
   the active profile's payload plan (`launcher/runner_plan.c`). Profiles may
   embed either a single `"payload"` or an ordered `"payloads"` combo list. Each
   ELF is stored raw-DEFLATE compressed inside `runner.elf` and inflated one at
   a time via `puff()` (`inflate.c`) right before `elfldr_spawn()`, then freed
   immediately. When `web_ui.auto_open` is enabled (**File Manager** and
   **Web Server**), `runner.elf` waits until the loopback TCP port starts
   accepting connections and opens the Web UI in a fresh PS5 browser session
   (`sceSystemServiceLaunchWebBrowser`). When `hide_after_launch` is enabled,
   `runner.elf` installs a RAM-only `SceShellUI` SQL `BuildWhereClause` filter
   plus an in-RAM `AsyncStorageNativeImpl` guard (`launcher/shellui_hide.c`).

When `payload.deduplicate` is enabled (the default), the launcher skips spawning
when a process matching `payload.process_name` already exists, so opening the
homescreen app again does not start a duplicate instance.

## Build

The build stages the upstream remote-loader sources without modifying the
submodule:

- `make page`: verify/download the active profile's payload (or build `store.elf`
  for `nano-store`), build its embedded one-shot launcher
  (`tools/build_launcher.sh`), then stage only remote-loader's Wobkot
  glue/runtime, `kexp`, the silent `app.js` runner, and the launcher into
  `build/autoloader/`.
- `make all`: stage the installer page, stable pointer and generated HTML;
  generate a compressed C registry and AppCache manifest; compile `installer.elf`
  with the PS5 SDK. The native build replaces the shared WebKit cleaner with
  `src/webkit_cleaner.c`, which closes `SceNKWebProcess` first (via `src/main.c`)
  and surgically deletes only the active installer's loopback origin
  (`http_127.0.0.1_<port>` / `http_localhost_<port>`) from
  `appcache/ApplicationCache.db` using SQLite (switching effective UID to the DB
  owner `uid=1` around SQLite access, refusing symlinks via `lstat()`, bounding
  paths, and resetting `ApplicationCache.db*` only on genuine SQLite corruption).
  `Dockerfile.sdk` builds the `ps5-nano-store-sdk` image with `libmicrohttpd`,
  `mbedTLS`, `libcurl`, `rsvg-convert`, and the Mozilla CA bundle.
- `make store`: embed `frontend/store/index.html` (with inlined `assets/*.svg`
  icons) and the Mozilla CA bundle via `tools/gen_store_assets.py`, then compile
  `store.elf` (`nano-store_v*.elf`) linking static `libcurl`, `mbedTLS`,
  `libmicrohttpd`, and `ps5-elfldr`.
- `make dev`: serve the generated page on `localhost:8123`.
- `make clean`: remove generated pages, registry and unversioned artifacts;
  retain verified downloads in `build/deps/` for offline rebuilds.

Build profiles live in `profiles/<id>.json` and are resolved by
`tools/profile_config.py` (selected via `PROFILE`, default `nano-store`). Each
profile sets its own `title_id`, loopback `port` (isolating its HTML5 AppCache
from other shortcuts, from **Nano JB** `WKKS00001`/`18182`, and from upstream
`WKAL00001`/`18181`), `app_name`, `thread_name`, icon, and payload source.

Initialize submodules recursively because remote-loader pins Wobkot as its own
submodule:

```sh
git submodule update --init --recursive
```

## Offline installation

The installer serves on `127.0.0.1:<port>` only. Action routes (`/install`,
`/exit`, and `/clear-webkit-data`) require `POST` with `X-WKALI-Request: 1`;
CORS is limited to the loopback installer origin. On all supported firmwares
(3.00–13.60), caching begins immediately in a blank browser window. Once caching
completes, the page validates `/app/<version>/__complete__`, calls `/install`
to create the homescreen shortcut and write
`/user/app/<title_id>/sce_sys/nano_meta.txt` (`repo=victorgmbraga/ps5-nano-store`),
and closes the browser automatically.

On a mid-download cache error or incomplete marker during the first attempt,
`/clear-webkit-data` schedules a one-shot cleanup in `src/main.c` that closes
`SceNKWebProcess`, waits via `wkal_wait_browser_closed()`, surgically clears
only `WKALI_PORT`'s origin in `ApplicationCache.db`, and relaunches with
`?retry=1`.

## PS5 Nano Store

`store/` implements the on-console app store, batch updater, and uninstaller
(`nano-store_v*.elf`):

1. **Fullscreen Loopback UI (`127.0.0.1:18199`):** On startup, `store/main.c`
   invokes `manager_enable_browser_fullscreen()` (`store/ps5_exec.c`), which
   inflates the pinned `owendswang/ps5-web-browser-fullscreen` helper
   (`assets_browser_fullscreen.h`) via `puff()` and runs it in a child process
   (best-effort, RAM-only 1920×1080 browser layout patch) before launching
   `http://127.0.0.1:18199/`. `store/http_server.c` serves the full-width,
   self-contained `frontend/store/index.html` UI (sorting installed apps ahead
   of not-installed ones, with local SVG icons embedded as data URIs plus
   dynamic catalog icon loading via `GET /api/icons`) and exposes
   `GET /api/status` plus hardened `POST` + `X-WKALI-Request: 1` +
   origin-checked action endpoints (`/api/refresh`, `/api/install`,
   `/api/update-all`, `/api/uninstall`, `/api/exit`).
2. **Federated Decoupled Catalog & Verified HTTPS:** `store/http_server.c`
   fetches and merges `manifest.json` from both
   `https://github.com/victorgmbraga/ps5-nano-jb/releases/latest/download/manifest.json`
   and the rolling `ps5-nano-store` catalog
   `https://github.com/victorgmbraga/ps5-nano-store/releases/download/catalog/manifest.json`
   (falling back to `releases/latest/download/manifest.json` if needed), plus a
   best-effort fetch of
   `https://github.com/victorgmbraga/ps5-nano-store/releases/download/catalog/icons.json`
   so brand-new catalog apps display custom SVG icons without rebuilding the
   Store binary. All transfers run over statically linked `libcurl` + `mbedTLS`
   with the embedded Mozilla CA bundle (`CURLOPT_CAINFO_BLOB`, strict TLS
   verification, HTTPS-only protocols and redirects) and a PS5 UDP DNS
   `getaddrinfo` fallback (`store/dns_fallback*.c`).
3. **Per-App Versioning, Installed Detection & Migration (`nano_meta.txt`):**
   Each utility shortcut in `catalog` carries its own upstream version
   (`version`/`tag` per profile entry, e.g. `0.28` for `elfldr`, `1.18` for
   `web-file-manager`), while `nano-store` tracks sequential Store releases
   (`v3`, `v4`, …). Both individual installers (`src/http_server.c`) and Nano
   Store write `/user/app/<title_id>/sce_sys/nano_meta.txt` recording
   `profile`, `version`, `title_id`, `app_name`, `repo`, `sha256` (recorded by
   Nano Store), and optional `suppress_app_ids`. `store/installed_scan.c`
   inspects `/user/app/`, detects per-app version bumps, installer-engine
   rebuilds (via `sha256` mismatch when the upstream version is unchanged), and
   legacy `ps5-nano-loader` / `nano-manager` / retired `kstuff-*` migrations.
   In GitHub Actions, `.github/workflows/catalog.yml` incrementally rebuilds
   only changed utility profiles into `catalog` (planned by
   `tools/catalog_plan.py`), while `.github/workflows/release.yml` cuts
   sequential Store releases only on Store or shared engine changes (and also
   attaches `manifest.json` to `vN` for backward compatibility with `v1`/`v2`
   clients).
4. **Sequential Batch Execution & Native Homebrew ZIP Packages:** For
   `/api/install` and `/api/update-all`, shortcut items (`kind=shortcut`)
   close the PS5 browser, download each release ELF to
   `/data/ps5_nano_store/tmp/` (enforcing the per-repo HTTPS URL prefix
   allow-list and 32 MiB cap), verify its SHA-256 digest (`store/sha256.c`),
   spawn the installer ELF via `elfldr_spawn()` (`store/ps5_exec.c`) waiting
   for exit, write `nano_meta.txt`, remove the temporary ELF, wait for the
   child browser to exit before the next item, and reopen the Store UI with a
   per-app summary. Native PS5 homebrew archives (`kind=homebrew_zip`, declared
   in the backward-compatible top-level `"packages"` array of `manifest.json`,
   e.g. **ProsperoStore** `PPSA99000`) download directly from their pinned
   upstream GitHub release URL (256 MiB cap), verify SHA-256, and extract
   without closing the browser via `store/zip_extract.c` (Stored/DEFLATE via
   `puff()`, IEEE CRC-32 checks, path-traversal/symlink/zip-bomb guards,
   `0777` permissions, `eboot.bin` + `sce_sys/param.json` check, and atomic
   staging swap into `/data/homebrew/<TITLE_ID>` for ShadowMountPlus).
5. **Safe Uninstallation:** `/api/uninstall` validates `title_id` strictly
   against managed Title IDs (rejecting retail/system/upstream IDs), calls
   `sceAppInstUtilAppUnInstall()`, removes residual files under
   `/user/app/<title_id>` (and `/data/homebrew/<title_id>` for `homebrew_zip`
   packages) without following symlinks, and releases duplicate suppression
   markers (both `ps5-nano-store:` and legacy `ps5-nano-loader:`).
6. **Homescreen Shortcut (`profiles/nano-store.json`):** The `nano-store`
   profile (`WKMG00001`, AppCache port `18191`, thread `wkmn.elf`) builds
   `store.elf` and embeds it raw-DEFLATE compressed into a standalone Media-tab
   shortcut (`nano-store-shortcut_v*.elf`), allowing cold-boot launch without a
   PC and clean self-updates since its AppCache port (`18191`) and installer
   thread (`wkmn.elf`) do not conflict with the running Store (`18199` /
   `wkmg.elf`).

## Verification

- `make test-native` runs remote-loader's stubbed native helper tests on Linux.
- `make test` runs all offline Python, C host unit, and Node.js test suites:
  `test_profiles.py`, `test_modular_build.py`, `test_http_policy.py`,
  `test_webkit_cleaner.py`, `test_browser_close.py`, `test_app_suppress.py`,
  `test_combo_runner.py`, `test_shellcore_guard.py`, `test_shellui_hide.py`,
  `test_home_placement.py`, `test_manifest.py`, `test_store.py`,
  `test_installer.js`, and `test_selection_flow.js`.

None of this can establish exploit reliability; that needs a PS5 hardware run.

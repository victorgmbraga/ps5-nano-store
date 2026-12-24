# Changelog

## Catalog Updates (rolling `catalog` release — no Store binary bump required)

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

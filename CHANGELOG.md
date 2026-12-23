# Changelog

## v2

* Updated **Nano Store** UI (`frontend/store/index.html`) and icon mapping (`tools/gen_store_assets.py`) for the unified **Nano JB** profile (`nano-jb`, `kstuff-ng + ShadowMountPlus + nanoDNS`) published by `victorgmbraga/ps5-nano-jb`, rendering a clean single-card Games-tab section while retaining multi-variant support if ever needed.
* Extended `store/installed_scan.c` (`manager_profile_needs_update()`) to detect profile-ID migrations as well as repository mismatches so retired `kstuff-ng` / `kstuff-shadowmount` / `kstuff-shadowmount-nanodns` and legacy `nano-manager` installs migrate cleanly in one click.

## v1

* Initial independent release of **PS5 Nano Store** (`victorgmbraga/ps5-nano-store`), successor to [ps5-nano-loader](https://github.com/victorgmbraga/ps5-nano-loader) (originally derived from [itsPLK/ps5-webkit-autoloader](https://github.com/itsPLK/ps5-webkit-autoloader)).
* Rebranded **Nano Manager** into **Nano Store** (`WKMG00001`, AppCache port `18191`, Web UI on `127.0.0.1:18199`) with a new storefront icon (`assets/nano-store-icon.svg`), standalone runner ELF (`nano-store_v1.elf`), and permanent homescreen shortcut installer (`nano-store-shortcut_v1.elf`).
* Preserved `WKMG00001` / `:18191` and added automatic repository-migration detection in `store/installed_scan.c` plus legacy marker compatibility in `src/app_suppress.c` so existing `ps5-nano-loader` / **Nano Manager** installations migrate cleanly without duplicating homescreen icons.
* Federated online catalog fetches and merges `manifest.json` from both **[ps5-nano-jb](https://github.com/victorgmbraga/ps5-nano-jb)** (`WKKS00001` jailbreak variants) and **`ps5-nano-store`** (Media-tab utility shortcuts: `pswloader`, `ps5-linux`, `elfldr`, `ftpsrv`, `websrv`, `ps5-smbd`, `web-file-manager`, `ps5save`, `nano-store`).
* Includes the hardened loopback HTTP installer, surgical per-origin SQLite WebKit AppCache cleaner (`src/webkit_cleaner.c`), `SceNKWebProcess` exit synchronization (`src/browser_close.c`), `SceShellCore` RAM crash guard, duplicate upstream shortcut suppression (`FMGR88888` / `FAKE00000`), and verified HTTPS (`libcurl` + `mbedTLS` + Mozilla CA bundle) with kernel-first UDP DNS fallback.

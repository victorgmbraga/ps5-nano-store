<p align="center">
  <img src="./assets/nano-store-icon.svg" width="128" alt="PS5 Nano Store" />
</p>

<h1 align="center">PS5 Nano Store</h1>

<p align="center">
  On-console PS5 homebrew shortcut store &amp; offline WebKit payload launchers.<br>
  Supports firmwares <b>3.00&ndash;13.60</b> via Wobkot Relapse.<br>
  Successor to <a href="https://github.com/victorgmbraga/ps5-nano-loader">ps5-nano-loader</a> (derived from <a href="https://github.com/itsPLK/ps5-webkit-autoloader">itsPLK/ps5-webkit-autoloader</a>)
</p>

## Why PS5 Nano Store?

WebKit exploits are usually loaded by pointing your PS5's DNS at a third-party server on the internet. If that server goes down, changes, or disappears, your setup breaks.

**PS5 Nano Store** combines an on-console online catalog (**Nano Store**) with a curated suite of lightweight, single-purpose offline homescreen shortcuts:

- **One store for everything.** Launch **Nano Store** directly from your PS5 homescreen (or via a single ELF) to browse, install, batch-update, or uninstall both **Nano Store** utility shortcuts and **[PS5 Nano JB](https://github.com/victorgmbraga/ps5-nano-jb)** over verified HTTPS — with automatic migration of legacy `ps5-nano-loader` / **Nano Manager** installs.
- **Self-contained cache, no third-party DNS.** After a one-time install, each shortcut's files live in the console's local HTML5 AppCache. No external host is needed.
- **Fully offline after setup.** Once installed, launch any utility shortcut directly from your PS5 homescreen — no PC, DNS server, or internet connection required (Wobkot Relapse runs fully offline).
- **Silent, one-shot execution.** Each shortcut embeds a pinned, SHA-256-verified ELF payload. Opening it runs the WebKit exploit on a blank screen, spawns the payload in its own process, applies a RAM-only `SceShellCore` crash guard, and returns automatically to Home. For Web UI apps (**Nano Store**, **File Manager**, **Web Server**, **PKG Manager**, **Garlic Save Manager**, **PrefBar**, **CheatRunner**, **App Dumper**, **PS4Mount**, **Disk Space Analyzer**, and **PS5Upload**), the same single shortcut acts as both launcher and web-interface opener: if the daemon is not running yet it runs the exploit, suppresses duplicate upstream shortcuts, and opens the Web UI; on subsequent launches in the same boot it detects the running loopback server and jumps straight to the Web UI without re-running the exploit.
- **Isolated and coexists cleanly.** Every profile uses its own PS5 Title ID and loopback AppCache port, and self-heal cache repair surgically clears only the active shortcut's origin in `ApplicationCache.db`, so shortcuts coexist safely with each other, with **Nano JB** (`WKKS00001` / `18182`), and with upstream `WebKit Autoloader` (`WKAL00001` / `18181`).

> Wobkot supports firmwares **3.00–13.60**, while each bundled payload only runs on the firmwares supported by that upstream release.

## Included Shortcuts (Profiles)

> **Looking for the `kstuff-ng` + `ShadowMountPlus` + `nanoDNS` jailbreak shortcut (`WKKS00001`, Games tab)?**
> It lives in its dedicated companion repository: **[victorgmbraga/ps5-nano-jb](https://github.com/victorgmbraga/ps5-nano-jb)** (direct PS5 User's Guide DNS installation at `147.224.218.57`, **Nano JB** homescreen label, automatic `127.0.0.1` DNS setup for `nanoDNS`, and automatic **Nano Store** installation!). **Nano Store** pulls the latest **Nano JB** release automatically from `victorgmbraga/ps5-nano-jb` so everything stays up to date in one place.

Pre-built **Nano Store** releases (`vN` with `nano-store_vN.elf` and `nano-store-shortcut_vN.elf`) and the rolling per-app utility catalog ([`catalog`](https://github.com/victorgmbraga/ps5-nano-store/releases/tag/catalog) with `nano-store-<profile>_v<app-ver>.elf`, `manifest.json`, and dynamic `icons.json`) are published on the [Releases](https://github.com/victorgmbraga/ps5-nano-store/releases) page:

<table>
  <tr>
    <td align="center" colspan="3">
      <img src="./assets/nano-store-icon.svg" width="64" alt="Nano Store" /><br>
      <b>Nano Store</b> <sup><i>on-console app store, installer &amp; updater</i></sup><br>
      <sub>by <a href="https://github.com/victorgmbraga/ps5-nano-store">victorgmbraga</a> &middot; Built-in PS5 Nano Store (<code>127.0.0.1:18199</code>)</sub><br>
      <sub>Browse, install, batch-update &amp; uninstall Nano Store and Nano JB shortcuts directly from your PS5</sub><br>
      <sub><code>WKMG00001</code> &middot; <code>:18191</code></sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="33%">
      <img src="./assets/kstuff-ng-icon.svg" width="64" alt="Nano JB" /><br>
      <b><a href="https://github.com/victorgmbraga/ps5-nano-jb">Nano JB</a></b> <sup><i>companion repo</i></sup><br>
      <sub>by <a href="https://github.com/victorgmbraga/ps5-nano-jb">victorgmbraga</a></sub><br>
      <sub><code>kstuff-ng</code> + <code>ShadowMountPlus</code> + <code>nanoDNS</code></sub><br>
      <sub>Games tab (1st slot, auto-hides, auto DNS)</sub><br>
      <sub><code>WKKS00001</code> &middot; <code>:18182</code> (via <code>ps5-nano-jb</code>)</sub>
    </td>
    <td align="center" width="33%">
      <img src="./assets/pswloader-icon.svg" width="64" alt="PSWloader" /><br>
      <b>PSWloader</b><br>
      <sub>by <a href="https://github.com/mr-Native/PSWloader">mr-Native</a> &middot; <code>v1.4.1</code></sub><br>
      <sub>Windows UEFI bootloader</sub><br>
      <sub><code>WKPW00001</code> &middot; <code>:18183</code></sub>
    </td>
    <td align="center" width="33%">
      <img src="./assets/ps5-linux-icon.svg" width="64" alt="PS5 Linux" /><br>
      <b>PS5 Linux</b><br>
      <sub>by <a href="https://github.com/VivaLaVent/ps5-bazzite-deck">VivaLaVent</a> &middot; <code>v3.5.14</code></sub><br>
      <sub>Linux kernel bootloader</sub><br>
      <sub><code>WKLN00001</code> &middot; <code>:18184</code></sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="33%">
      <img src="./assets/icon.svg" width="64" alt="ELF Loader" /><br>
      <b>ELF Loader</b><br>
      <sub>by <a href="https://github.com/ps5-payload-dev/elfldr">John Törnblom</a> &middot; <code>v0.28</code></sub><br>
      <sub>Payload socket <code>:9021</code></sub><br>
      <sub><code>WKEL00001</code> &middot; <code>:18185</code></sub>
    </td>
    <td align="center" width="33%">
      <img src="./assets/ftpsrv-icon.svg" width="64" alt="FTP Server" /><br>
      <b>FTP Server</b><br>
      <sub>by <a href="https://github.com/ps5-payload-dev/ftpsrv">John Törnblom</a> &middot; <code>v0.23</code></sub><br>
      <sub>FTP server <code>:2121</code></sub><br>
      <sub><code>WKFT00001</code> &middot; <code>:18186</code></sub>
    </td>
    <td align="center" width="33%">
      <img src="./assets/ps5-smbd-icon.svg" width="64" alt="SMB Server" /><br>
      <b>SMB Server</b><br>
      <sub>by <a href="https://github.com/Marice/ps5-smbd">Marice</a> &middot; <code>v0.3.0</code></sub><br>
      <sub>SMB2/3 shares <code>:445</code> (<code>ps5</code>/<code>ps5</code>)</sub><br>
      <sub><code>WKSM00001</code> &middot; <code>:18188</code></sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="33%">
      <img src="./assets/websrv-icon.svg" width="64" alt="Web Server" /><br>
      <b>Web Server</b><br>
      <sub>by <a href="https://github.com/ps5-payload-dev/websrv">John Törnblom</a> &middot; <code>v0.35</code></sub><br>
      <sub>Homebrew web hub <code>:8080</code></sub><br>
      <sub><code>WKWS00001</code> &middot; <code>:18187</code></sub>
    </td>
    <td align="center" width="33%">
      <img src="./assets/web-file-manager-icon.svg" width="64" alt="File Manager" /><br>
      <b>File Manager</b><br>
      <sub>by <a href="https://github.com/owendswang/ps5-web-file-manager">owendswang</a> &middot; <code>v1.18</code></sub><br>
      <sub>Web file manager <code>:8888</code></sub><br>
      <sub><code>WKFM00001</code> &middot; <code>:18189</code></sub>
    </td>
    <td align="center" width="33%">
      <img src="./assets/ps5save-icon.svg" width="64" alt="PS5Save" /><br>
      <b>PS5Save</b><br>
      <sub>by <a href="https://github.com/heni0xyz/PS5Save">heni0xyz</a> &middot; <code>v4</code></sub><br>
      <sub>USB save backup (<code>backup.conf</code>)</sub><br>
      <sub><code>WKSV00001</code> &middot; <code>:18190</code></sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="33%">
      <img src="./assets/pkg-manager-icon.svg" width="64" alt="PKG Manager" /><br>
      <b>PKG Manager</b><br>
      <sub>by <a href="https://github.com/itsPLK/ps5-pkg-manager">itsPLK</a> &middot; <code>v1.5.1</code></sub><br>
      <sub>USB, disc &amp; SMB PKG installer <code>:8844</code></sub><br>
      <sub><code>WKPK00001</code> &middot; <code>:18192</code></sub>
    </td>
    <td align="center" width="33%">
      <img src="./assets/garlic-savemgr-icon.svg" width="64" alt="Garlic Save Manager" /><br>
      <b>Garlic Save Manager</b><br>
      <sub>by <a href="https://github.com/earthonion/garlic-savemgr">earthonion</a> &middot; <code>v2.0.8</code></sub><br>
      <sub>Save decrypt/encrypt Web UI <code>:8082</code></sub><br>
      <sub><code>WKGS00001</code> &middot; <code>:18193</code></sub>
    </td>
    <td align="center" width="33%">
      <img src="./assets/prefbar-icon.svg" width="64" alt="PrefBar" /><br>
      <b>PrefBar</b><br>
      <sub>by <a href="https://github.com/X1NONs/PrefBar">X1NONs</a> &middot; <code>v0.4.0</code></sub><br>
      <sub>FPS &amp; hardware HUD overlay <code>:8998</code></sub><br>
      <sub><code>WKPB00001</code> &middot; <code>:18194</code></sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="33%">
      <img src="./assets/cheatrunner-icon.svg" width="64" alt="CheatRunner" /><br>
      <b>CheatRunner</b><br>
      <sub>by <a href="https://github.com/notmaj0r/CheatRunner">notmaj0r</a> &middot; <code>v0.18.1</code></sub><br>
      <sub>Web cheat &amp; patch trainer <code>:9999</code></sub><br>
      <sub><code>WKCR00001</code> &middot; <code>:18195</code></sub>
    </td>
    <td align="center" width="33%">
      <img src="./assets/ps5-app-dumper-icon.svg" width="64" alt="App Dumper" /><br>
      <b>App Dumper</b><br>
      <sub>by <a href="https://github.com/EchoStretch/ps5-app-dumper">EchoStretch</a> &middot; <code>v2.10</code></sub><br>
      <sub>USB game dumper Web UI <code>:8081</code></sub><br>
      <sub><code>WKAD00001</code> &middot; <code>:18196</code></sub>
    </td>
    <td align="center" width="33%">
      <img src="./assets/ps4mount-icon.svg" width="64" alt="PS4Mount" /><br>
      <b>PS4Mount</b><br>
      <sub>by <a href="https://github.com/gasb07/ps4mount">gasb07</a> &middot; <code>v0.8.0</code></sub><br>
      <sub>Run PS4 FPKGs from USB <code>:8770</code></sub><br>
      <sub><code>WKPM00001</code> &middot; <code>:18197</code></sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="33%">
      <img src="./assets/disk-space-analyzer-icon.svg" width="64" alt="Disk Space Analyzer" /><br>
      <b>Disk Space Analyzer</b><br>
      <sub>by <a href="https://github.com/igorwojda/ps5-disk-space-analyzer">igorwojda</a> &middot; <code>v1.6.2</code></sub><br>
      <sub>Storage analyzer Web UI <code>:8833</code></sub><br>
      <sub><code>WKDA00001</code> &middot; <code>:18198</code></sub>
    </td>
    <td align="center" width="33%">
      <img src="./assets/date-time-sync-icon.svg" width="64" alt="Date &amp; Time Sync" /><br>
      <b>Date &amp; Time Sync</b><br>
      <sub>by <a href="https://github.com/kerrdec97/ps5-date-time-sync">kerrdec97</a> &middot; <code>v1.0.0</code></sub><br>
      <sub>One-shot NTP clock sync</sub><br>
      <sub><code>WKDT00001</code> &middot; <code>:18200</code></sub>
    </td>
    <td align="center" width="33%">
      <img src="./assets/ps5upload-icon.svg" width="64" alt="PS5Upload" /><br>
      <b>PS5Upload</b><br>
      <sub>by <a href="https://github.com/phantomptr/ps5upload">PhantomPtr</a> &middot; <code>v14.0.1</code></sub><br>
      <sub>Transfer &amp; console suite <code>:9120</code> / Web UI <code>:9180</code></sub><br>
      <sub><code>WKUP00001</code> &middot; <code>:18201</code></sub>
    </td>
  </tr>
</table>

### Nano JB (`WKKS00001`) — Maintained in [`ps5-nano-jb`](https://github.com/victorgmbraga/ps5-nano-jb)

**Nano JB** is a unified, all-in-one jailbreak shortcut (`kstuff-ng` + `ShadowMountPlus` + `nanoDNS`, Games tab 1st slot, RAM-only auto-hide, automatic `127.0.0.1` DNS configuration) built and released in **[victorgmbraga/ps5-nano-jb](https://github.com/victorgmbraga/ps5-nano-jb)**. Installing **Nano JB** automatically installs **Nano Store** (`WKMG00001`) as well when not already installed or up to date. You can install or update **Nano JB** either:
- directly inside **Nano Store** (which fetches `ps5-nano-jb`'s `manifest.json` automatically alongside `ps5-nano-store`),
- via the public closed DNS (`147.224.218.57`) from your PS5's **User's Guide** *(installs both Nano JB and Nano Store in one shot)*, or
- by downloading `nano-jb_vN.elf` from [ps5-nano-jb Releases](https://github.com/victorgmbraga/ps5-nano-jb/releases).

<details>
<summary><i>Full profile &amp; release ELF reference (`ps5-nano-store`)</i></summary>

| Profile (`PROFILE=`) | Release / Tag | Release ELF | Homescreen App | Placement | Title ID / AppCache Port |
|---|---|---|---|---|---|
| `store` *(standalone ELF)* | `vN` *(latest)* | `nano-store_vN.elf` | — *(runs immediately)* | — | — *(UI `:18199`)* |
| `nano-store` *(default)* | `vN` *(latest)* | `nano-store-shortcut_vN.elf` | **Nano Store** | Media tab | `WKMG00001` / `18191` |
| `pswloader` | `catalog` | `nano-store-pswloader_v<ver>.elf` | **PSWloader** | Media tab | `WKPW00001` / `18183` |
| `ps5-linux` | `catalog` | `nano-store-ps5-linux_v<ver>.elf` | **PS5 Linux** | Media tab | `WKLN00001` / `18184` |
| `elfldr` | `catalog` | `nano-store-elfldr_v<ver>.elf` | **ELF Loader** | Media tab | `WKEL00001` / `18185` |
| `ftpsrv` | `catalog` | `nano-store-ftpsrv_v<ver>.elf` | **FTP Server** | Media tab | `WKFT00001` / `18186` |
| `websrv` | `catalog` | `nano-store-websrv_v<ver>.elf` | **Web Server** | Media tab | `WKWS00001` / `18187` |
| `ps5-smbd` | `catalog` | `nano-store-ps5-smbd_v<ver>.elf` | **SMB Server** | Media tab | `WKSM00001` / `18188` |
| `web-file-manager` | `catalog` | `nano-store-web-file-manager_v<ver>.elf` | **File Manager** | Media tab | `WKFM00001` / `18189` |
| `ps5save` | `catalog` | `nano-store-ps5save_v<ver>.elf` | **PS5Save** | Media tab | `WKSV00001` / `18190` |
| `pkg-manager` | `catalog` | `nano-store-pkg-manager_v<ver>.elf` | **PKG Manager** | Media tab | `WKPK00001` / `18192` |
| `garlic-savemgr` | `catalog` | `nano-store-garlic-savemgr_v<ver>.elf` | **Garlic Save Manager** | Media tab | `WKGS00001` / `18193` |
| `prefbar` | `catalog` | `nano-store-prefbar_v<ver>.elf` | **PrefBar** | Media tab | `WKPB00001` / `18194` |
| `cheatrunner` | `catalog` | `nano-store-cheatrunner_v<ver>.elf` | **CheatRunner** | Media tab | `WKCR00001` / `18195` |
| `ps5-app-dumper` | `catalog` | `nano-store-ps5-app-dumper_v<ver>.elf` | **App Dumper** | Media tab | `WKAD00001` / `18196` |
| `ps4mount` | `catalog` | `nano-store-ps4mount_v<ver>.elf` | **PS4Mount** | Media tab | `WKPM00001` / `18197` |
| `disk-space-analyzer` | `catalog` | `nano-store-disk-space-analyzer_v<ver>.elf` | **Disk Space Analyzer** | Media tab | `WKDA00001` / `18198` |
| `date-time-sync` | `catalog` | `nano-store-date-time-sync_v<ver>.elf` | **Date &amp; Time Sync** | Media tab | `WKDT00001` / `18200` |
| `ps5upload` | `catalog` | `nano-store-ps5upload_v<ver>.elf` | **PS5Upload** | Media tab | `WKUP00001` / `18201` |

</details>

> **Compatibility note:**
> - Do **not** launch **PS5 Linux** or **PSWloader** after **kstuff-ng** in the same boot — always launch OS loaders from a clean reboot.
> - **Nano Store**, **ELF Loader**, **FTP Server**, **Web Server**, **SMB Server**, **File Manager**, **PS5Save**, **PKG Manager**, **Garlic Save Manager**, **PrefBar**, **CheatRunner**, **App Dumper**, **Disk Space Analyzer**, **Date &amp; Time Sync**, and **PS5Upload** can be launched standalone from the Media tab; **PS4Mount** (and FPKG installs/launches) requires **Nano JB** (`kstuff-ng`) for fake PKG support.

## Setup Instructions

You need an existing jailbreak to send the initial ELF to your PS5.

### Option A: PS5 Nano Store *(Recommended — On-Console Store, Updater & Uninstaller)*

Send a single ELF to your PS5 to install, update, or uninstall any shortcut directly from the PS5 browser:

1. Download `nano-store-shortcut_vN.elf` (installs the permanent **Nano Store** homescreen shortcut `WKMG00001` in the **Media** tab so you can launch it anytime without a PC; cleanly replaces any previous **Nano Manager** tile) or `nano-store_vN.elf` (runs **Nano Store** immediately without installing) from the [Releases](https://github.com/victorgmbraga/ps5-nano-store/releases) page.
2. Send it to your PS5 using your existing payload loader (for example `elfldr`).
3. Launch **Nano Store** (`http://127.0.0.1:18199/`). It fetches the latest release catalogs (`manifest.json`) from both **[ps5-nano-jb](https://github.com/victorgmbraga/ps5-nano-jb)** and **`ps5-nano-store`** over verified HTTPS and scans already-installed shortcuts under `/user/app/`:
   - **Install:** select **Nano JB** (`WKKS00001`, sourced from `ps5-nano-jb`) and/or any Media-tab utility shortcuts, then select **Install Selected**.
   - **Update Installed:** batch-updates every installed shortcut (including legacy `ps5-nano-loader` / **Nano Manager** / retired `kstuff-*` variant installs) to the latest release from its respective repository.
   - **Uninstall:** removes any managed **Nano Store** / **Nano JB** shortcut (also works offline).
4. **Nano Store** automatically clears `NPXS40002`'s query cache and reloads the PS5 homescreen in place so newly installed or removed shortcuts apply immediately without rebooting (if in-place reload is unavailable on a firmware, reboot once to apply all homescreen changes).

### Option B: Individual Profile Installer *(Offline)*

1. Download the desired `nano-store-<profile>_v<ver>.elf` (for example `nano-store-elfldr_v0.28.elf`) from the rolling [`catalog`](https://github.com/victorgmbraga/ps5-nano-store/releases/tag/catalog) release — or `nano-jb_vN.elf` from [ps5-nano-jb Releases](https://github.com/victorgmbraga/ps5-nano-jb/releases).
2. Send it to your PS5 using your existing payload loader (for example `elfldr`).
3. The installer silently opens the browser to cache the homescreen page, registers the shortcut app, closes the browser, and exits.
4. **Reboot once**, then launch the shortcut from the PS5 homescreen.

## How to Use

After the one-time install, launch the shortcut directly from the homescreen (**Games** tab for **Nano JB**; **Media** tab for **Nano Store** and all utility apps).

The browser stays intentionally blank during execution, starts the embedded payload automatically, and either closes back to Home or opens the app's Web UI (**Nano Store**, **File Manager**, **Web Server**, **PKG Manager**, **Garlic Save Manager**, **PrefBar**, **CheatRunner**, **App Dumper**, **PS4Mount**, **Disk Space Analyzer**, **PS5Upload**). There is no `autoload.txt` or runtime payload configuration.

## Security & Hardening

- The installer and **Nano Store** HTTP servers bind strictly to `127.0.0.1` and enforce an origin allow-list instead of `*` CORS.
- Mutating routes require `POST` plus the `X-WKALI-Request: 1` header.
- **Nano Store** downloads only over verified HTTPS (`libcurl` + `mbedTLS` + embedded Mozilla CA bundle), restricts download URLs to `victorgmbraga/ps5-nano-store` and `victorgmbraga/ps5-nano-jb` GitHub Releases, enforces a 32 MiB cap, and verifies SHA-256 checksums before executing any installer ELF.
- Clearing WebKit data during self-heal closes `SceNKWebProcess` first and surgically removes only the active shortcut's loopback origin (`http_127.0.0.1_<port>`) from `ApplicationCache.db` (never following symlinks, rejecting over-long paths, and leaving all other shortcuts' AppCaches and cookies untouched).
- The `/logs` stream and `/version` endpoint were removed.

If you need Payload Manager, `autoload.txt`, or a PC-hosted first install, see [itsPLK/ps5-webkit-autoloader](https://github.com/itsPLK/ps5-webkit-autoloader).

## Additional Info

<details>
<summary><i>Migrating from ps5-nano-loader / Nano Manager?</i></summary>

Send `nano-store-shortcut_vN.elf` (or `nano-store_vN.elf`) once via `elfldr`. **Nano Store** keeps the same `WKMG00001` Title ID and `:18191` port as **Nano Manager**, so it replaces the tile cleanly without duplicating icons on your homescreen. Once opened, click **Update Installed** to migrate all your other shortcuts cleanly to `ps5-nano-store` and `ps5-nano-jb`.
</details>

<details>
<summary><i>What happens if the AppCache download is corrupted during install?</i></summary>

The installer has a silent one-shot cache self-heal (`?retry=1` loop guard). If triggered, it closes the browser and surgically clears only the active shortcut's origin (`http_127.0.0.1_<port>`) from `ApplicationCache.db` before retrying — other installed shortcuts and cookies are left untouched (only falling back to resetting `ApplicationCache.db*` if SQLite itself reports database corruption).
</details>

<details>
<summary><i>How are bundled payload versions &amp; the rolling catalog managed?</i></summary>

Each utility profile in `profiles/*.json` pins an exact upstream release tag and SHA-256 digest (checked weekly in CI via `tools/check_updates.py`). Utility shortcuts are **decoupled** from **Nano Store** releases:

- Editing or adding a utility profile under `profiles/*.json` (or its SVG icon under `assets/*.svg`) triggers `.github/workflows/catalog.yml`, which rebuilds **only** the affected app(s) with their own upstream version (e.g. `nano-store-elfldr_v0.28.elf`), merges `manifest.json` + dynamic `icons.json` into the fixed [`catalog`](https://github.com/victorgmbraga/ps5-nano-store/releases/tag/catalog) release, and cleans up superseded ELFs — **without** cutting a new `vN` Store release.
- New Store releases (`v3`, `v4`, …) are cut only when Store code/UI (`store/`, `frontend/store/`) or the shared installer/launcher engine changes. Engine changes automatically rebuild catalog ELFs while preserving per-app versions; **Nano Store** detects engine rebuilds via the ELF SHA-256 recorded in `nano_meta.txt`.
</details>

## For Developers

If you want to create or test standalone JavaScript WebKit payloads over the network (port `9027`), check out [ps5-webkit-remote-loader](https://github.com/itsPLK/ps5-webkit-remote-loader), which this project builds on.

### Building

Clone with recursive submodules:

```sh
git clone --recurse-submodules https://github.com/victorgmbraga/ps5-nano-store.git
```

Build an ELF using **Docker** or **rootless Podman** (builds the `ps5-nano-store-sdk` image automatically on first run):

```sh
# Default profile: Nano Store homescreen shortcut installer (nano-store-shortcut_v*.elf)
./build_release.sh

# Standalone runnable Nano Store ELF (nano-store_v*.elf)
PROFILE=store ./build_release.sh

# Specific utility profile
PROFILE=ps5-linux ./build_release.sh

# Optional version / behavior overrides
PROFILE=elfldr BUILD_TYPE=stable CUSTOM_VERSION=custom ./build_release.sh
```

Useful `Makefile` targets:

- `make test` — runs all offline Python and Node.js test suites (profiles, modular staging, HTTP policy, WebKit cleaner, browser close, duplicate suppression, `SceShellCore` guard, `SceShellUI` hide, home placement, release manifest, Store C modules, installer & runner flows).
- `make test-native` — runs the stubbed native installer helper tests.
- `make all` / `make store` / `make page` — compiles directly on the host (requires a local [ps5-payload-sdk](https://github.com/ps5-payload-dev/sdk) via `PS5_PAYLOAD_SDK` or `/opt/ps5-payload-sdk`; `./build_release.sh` runs inside the `ps5-nano-store-sdk` container built from `Dockerfile.sdk`).
- `make dev` — serves the built homescreen page locally at `http://127.0.0.1:8123` for preview.
- `python3 tools/check_updates.py` — checks GitHub for newer upstream releases across all pinned profiles.

See [ARCHITECTURE.md](ARCHITECTURE.md) for full details on Wobkot/Relapse staging, the two-stage `SceRedisServer` bootstrapper + disposable `runner.elf`, `SceShellCore` RAM guard, surgical AppCache cleaner, and the **Nano Store** architecture.

### Creating Custom Profiles

Each file in `profiles/<name>.json` defines an independent PS5 homescreen shortcut with its own **Title ID**, **loopback port** (required for isolated HTML5 AppCache), **display name**, **icon** (SVG or `512×512` 8-bit non-interlaced RGB/RGBA PNG), and **embedded ELF payload** (pinned GitHub release or local ELF):

```json
{
  "id": "klogsrv",
  "app_name": "Kernel Log",
  "title_id": "WKKL00001",
  "port": 18192,
  "thread_name": "wkkl.elf",
  "elf_prefix": "nano-store-klogsrv",
  "icon": "assets/icon.svg",
  "payload": {
    "name": "klogsrv",
    "process_name": "klogsrv.elf",
    "repo": "ps5-payload-dev/klogsrv",
    "tag": "v0.9",
    "asset": "klogsrv-ps5.elf",
    "sha256": "<64-char sha256>",
    "deduplicate": true
  }
}
```

- **Local ELF:** replace `repo`/`tag`/`asset` with `"path": "local/my-payload.elf"` (with optional `"sha256"`).
- **Multi-payload combo profiles:** replace `"payload": { ... }` with `"payloads": [ { ... }, { ... } ]` (up to 8 sequential ELFs). Each entry is stored raw-DEFLATE compressed inside `runner.elf`, inflated one at a time via `puff()`, and supports per-item `"deduplicate"`, `"retry_on_early_exit"`, `"verify_ms"`, `"delay_after_ms"`, and `"required"`.
- **Optional homescreen behavior:**
  - `"hide_after_launch": true` — hides the shortcut in `SceShellUI` RAM after a confirmed launch until reboot.
  - `"display_location": 138` and `"sort_priority": 50` — places the shortcut in the **Games** tab first slot.
  - `"web_ui": { "port": 8888, "path": "/", "probe_path": "/icon0.png", "auto_open": true }` — enables single-shortcut Web UI fast-path routing.
  - `"suppress_app_ids": ["FMGR88888"]` — prevents unmodified upstream daemons from installing a duplicate homescreen shortcut alongside the unified **Nano Store** tile.
- **Reserved Title IDs and ports:** avoid colliding with upstream `WKAL00001`/`18181`, remote-loader `WKRL00001`/`18180`, Store HTTP port `18199`, **Nano JB** `WKKS00001`/`18182`, and the included profiles (`WKPW00001`/`18183`, `WKLN00001`/`18184`, `WKEL00001`/`18185`, `WKFT00001`/`18186`, `WKWS00001`/`18187`, `WKSM00001`/`18188`, `WKFM00001`/`18189`, `WKSV00001`/`18190`, `WKMG00001`/`18191`).

## Credits

* **[itsPLK](https://github.com/itsPLK)** — original [ps5-webkit-autoloader](https://github.com/itsPLK/ps5-webkit-autoloader) and [ps5-webkit-remote-loader](https://github.com/itsPLK/ps5-webkit-remote-loader)
* **[ufm42](https://github.com/ufm42)** — [Wobkot](https://github.com/ufm42/wobkot), the active userland, ROP, and Relapse base
* **[soniciso1](https://github.com/soniciso1)**, **[ntfargo](https://github.com/ntfargo)** & contributors — [Relapse](https://github.com/soniciso1/relapse)
* **[john-tornblom](https://github.com/john-tornblom)** — [ps5-payload-sdk](https://github.com/ps5-payload-dev/sdk), [elfldr](https://github.com/ps5-payload-dev/elfldr), [ftpsrv](https://github.com/ps5-payload-dev/ftpsrv), and [websrv](https://github.com/ps5-payload-dev/websrv)
* **[EchoStretch](https://github.com/EchoStretch)** — [kstuff-ng](https://github.com/EchoStretch/kstuff-ng)
* **[drakmor](https://github.com/drakmor)** — [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) and [nanoDNS](https://github.com/drakmor/nanoDNS)
* **[mr-Native](https://github.com/mr-Native)** — [PSWloader](https://github.com/mr-Native/PSWloader)
* **[ps5-linux](https://github.com/ps5-linux/ps5-linux-loader)** & **[VivaLaVent](https://github.com/VivaLaVent/ps5-bazzite-deck)** — PS5 Linux loader
* **[Marice](https://github.com/Marice)** — [ps5-smbd](https://github.com/Marice/ps5-smbd)
* **[owendswang](https://github.com/owendswang)** — [ps5-web-file-manager](https://github.com/owendswang/ps5-web-file-manager) and [ps5-syslang](https://github.com/owendswang/ps5-syslang) (`SceShellUI` thread bootstrap reference)
* **[heni0xyz](https://github.com/heni0xyz)** — [PS5Save](https://github.com/heni0xyz/PS5Save)
* **[skimasklover](https://github.com/skimasklover/Relapse-RDR2-Fix)** — upstream reference for the `SceShellCore` guard
* See [ps5-webkit-remote-loader](https://github.com/itsPLK/ps5-webkit-remote-loader) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for runtime, toolchain, and third-party license notices.
* Everyone else contributing to the PS5 homebrew scene.

## Disclaimer

This tool is provided as-is for research and development purposes only. Use at your own risk. The developers are not responsible for any damage, data loss, or consequences resulting from the use of this software.

## License

This project is licensed under the GPL-3.0 License — see [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for bundled payload licenses and required notices (including the `PolyForm-Noncommercial-1.0.0` notice for `PSWloader`).

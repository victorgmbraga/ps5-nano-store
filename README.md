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

WebKit exploits are usually loaded by pointing the PS5's DNS at a third-party server. If that server goes down, changes, or disappears, your setup breaks. PS5 Nano Store replaces it with an on-console catalog (**Nano Store**) and a set of small, single-purpose homescreen shortcuts:

- **One store for everything.** From the homescreen (or a single ELF), browse, install, or batch-update the utility shortcuts and **[PS5 Nano JB](https://github.com/victorgmbraga/ps5-nano-jb)** over verified HTTPS. Legacy `ps5-nano-loader` / **Nano Manager** installs are migrated automatically.
- **Fully offline after setup.** Each shortcut's files live in the console's local HTML5 AppCache, so no PC, DNS server, external host, or internet connection is needed to launch it (Wobkot Relapse runs fully offline).
- **Silent, one-shot launch.** Each shortcut embeds a pinned, SHA-256-verified ELF. Opening it runs the WebKit exploit on a blank screen, spawns the payload in its own process, applies a RAM-only `SceShellCore` crash guard, and returns to Home.
- **One shortcut per Web UI app** (🌐 in the [table below](#included-shortcuts)). The same tile is both launcher and Web UI opener: on first launch it runs the exploit, suppresses duplicate upstream shortcuts, and opens the Web UI; later launches in the same boot detect the running loopback server and go straight to the Web UI without re-running the exploit.
- **Isolated shortcuts.** Each profile has its own Title ID and loopback AppCache port, and cache self-heal clears only the active shortcut's origin in `ApplicationCache.db`. Shortcuts coexist with each other, with **Nano JB** (`WKKS00001` / `18182`), and with upstream **WebKit Autoloader** (`WKAL00001` / `18181`).

> Wobkot supports firmwares **3.00–13.60**, but each bundled payload only runs on the firmwares its upstream release supports.

## Included Shortcuts

Downloads are on the [Releases](https://github.com/victorgmbraga/ps5-nano-store/releases) page:

| What | Release | File |
|---|---|---|
| **Nano Store**, homescreen shortcut (profile `nano-store`, default) | `vN` | `nano-store-shortcut_vN.elf` |
| **Nano Store**, run once without installing (profile `store`) | `vN` | `nano-store_vN.elf` |
| Utility shortcuts | rolling [`catalog`](https://github.com/victorgmbraga/ps5-nano-store/releases/tag/catalog) | `nano-store-<profile>_v<app-ver>.elf`, plus `manifest.json` and dynamic `icons.json` |
| **Nano JB** | [ps5-nano-jb Releases](https://github.com/victorgmbraga/ps5-nano-jb/releases) | `nano-jb_vN.elf` |

All shortcuts are placed in the **Media** tab, except **Nano JB** (**Games** tab). 🌐 = opens a Web UI.

<table>
  <tr><th></th><th>App</th><th>Function</th><th>Profile (<code>PROFILE=</code>)</th><th>Title ID / AppCache port</th></tr>
  <tr>
    <td><img src="./assets/nano-store-icon.svg" width="40" alt="Nano Store" /></td>
    <td><b>Nano Store</b> 🌐<br><sub>by <a href="https://github.com/victorgmbraga/ps5-nano-store">victorgmbraga</a></sub></td>
    <td>On-console store, installer &amp; updater; UI at <code>127.0.0.1:18199</code></td>
    <td><code>nano-store</code><br><code>store</code> <sub>(no tile)</sub></td>
    <td><code>WKMG00001</code> / <code>18191</code></td>
  </tr>
  <tr>
    <td><img src="./assets/kstuff-ng-icon.svg" width="40" alt="Nano JB" /></td>
    <td><b><a href="https://github.com/victorgmbraga/ps5-nano-jb">Nano JB</a></b><br><sub>by victorgmbraga &middot; companion repo</sub></td>
    <td><code>kstuff-ng</code> + <code>ShadowMountPlus</code> + <code>nanoDNS</code> + loopback <code>elfldr</code> <code>127.0.0.1:9021</code> (<a href="#nano-jb">details</a>)</td>
    <td>— <sub>(built in <code>ps5-nano-jb</code>)</sub></td>
    <td><code>WKKS00001</code> / <code>18182</code></td>
  </tr>
  <tr>
    <td><img src="./assets/pswloader-icon.svg" width="40" alt="PSWloader" /></td>
    <td><b>PSWloader</b><br><sub>by <a href="https://github.com/mr-Native/PSWloader">mr-Native</a> &middot; <code>v1.4.4-beta.1</code></sub></td>
    <td>Windows UEFI bootloader</td>
    <td><code>pswloader</code></td>
    <td><code>WKPW00001</code> / <code>18183</code></td>
  </tr>
  <tr>
    <td><img src="./assets/ps5-linux-icon.svg" width="40" alt="PS5 Linux" /></td>
    <td><b>PS5 Linux</b><br><sub>by <a href="https://github.com/VivaLaVent/ps5-bazzite-deck">VivaLaVent</a> &middot; <code>v3.5.24</code></sub></td>
    <td>Linux kernel bootloader</td>
    <td><code>ps5-linux</code></td>
    <td><code>WKLN00001</code> / <code>18184</code></td>
  </tr>
  <tr>
    <td><img src="./assets/icon.svg" width="40" alt="ELF Loader" /></td>
    <td><b>ELF Loader</b><br><sub>by <a href="https://github.com/ps5-payload-dev/elfldr">John Törnblom</a> &middot; <code>v0.28</code></sub></td>
    <td>Payload socket <code>:9021</code></td>
    <td><code>elfldr</code></td>
    <td><code>WKEL00001</code> / <code>18185</code></td>
  </tr>
  <tr>
    <td><img src="./assets/ftpsrv-icon.svg" width="40" alt="FTP Server" /></td>
    <td><b>FTP Server</b><br><sub>by <a href="https://github.com/ps5-payload-dev/ftpsrv">John Törnblom</a> &middot; <code>v0.23</code></sub></td>
    <td>FTP server <code>:2121</code></td>
    <td><code>ftpsrv</code></td>
    <td><code>WKFT00001</code> / <code>18186</code></td>
  </tr>
  <tr>
    <td><img src="./assets/websrv-icon.svg" width="40" alt="Web Server" /></td>
    <td><b>Web Server</b> 🌐<br><sub>by <a href="https://github.com/ps5-payload-dev/websrv">John Törnblom</a> &middot; <code>v0.35</code></sub></td>
    <td>Homebrew web hub <code>:8080</code></td>
    <td><code>websrv</code></td>
    <td><code>WKWS00001</code> / <code>18187</code></td>
  </tr>
  <tr>
    <td><img src="./assets/ps5-smbd-icon.svg" width="40" alt="SMB Server" /></td>
    <td><b>SMB Server</b><br><sub>by <a href="https://github.com/Marice/ps5-smbd">Marice</a> &middot; <code>v0.3.0</code></sub></td>
    <td>SMB2/3 shares <code>:445</code> (<code>ps5</code>/<code>ps5</code>)</td>
    <td><code>ps5-smbd</code></td>
    <td><code>WKSM00001</code> / <code>18188</code></td>
  </tr>
  <tr>
    <td><img src="./assets/web-file-manager-icon.svg" width="40" alt="File Manager" /></td>
    <td><b>File Manager</b> 🌐<br><sub>by <a href="https://github.com/owendswang/ps5-web-file-manager">owendswang</a> &middot; <code>v1.18</code></sub></td>
    <td>Web file manager <code>:8888</code></td>
    <td><code>web-file-manager</code></td>
    <td><code>WKFM00001</code> / <code>18189</code></td>
  </tr>
  <tr>
    <td><img src="./assets/ps5save-icon.svg" width="40" alt="PS5Save" /></td>
    <td><b>PS5Save</b><br><sub>by <a href="https://github.com/heni0xyz/PS5Save">heni0xyz</a> &middot; <code>v4</code></sub></td>
    <td>USB save backup (<code>backup.conf</code>)</td>
    <td><code>ps5save</code></td>
    <td><code>WKSV00001</code> / <code>18190</code></td>
  </tr>
  <tr>
    <td><img src="./assets/pkg-manager-icon.svg" width="40" alt="PKG Manager" /></td>
    <td><b>PKG Manager</b> 🌐<br><sub>by <a href="https://github.com/itsPLK/ps5-pkg-manager">itsPLK</a> &middot; <code>v1.5.2</code></sub></td>
    <td>USB, disc &amp; SMB PKG installer <code>:8844</code></td>
    <td><code>pkg-manager</code></td>
    <td><code>WKPK00001</code> / <code>18192</code></td>
  </tr>
  <tr>
    <td><img src="./assets/garlic-savemgr-icon.svg" width="40" alt="Garlic Save Manager" /></td>
    <td><b>Garlic Save Manager</b> 🌐<br><sub>by <a href="https://github.com/earthonion/garlic-savemgr">earthonion</a> &middot; <code>v2.0.12</code></sub></td>
    <td>Save decrypt/encrypt <code>:8082</code></td>
    <td><code>garlic-savemgr</code></td>
    <td><code>WKGS00001</code> / <code>18193</code></td>
  </tr>
  <tr>
    <td><img src="./assets/prefbar-icon.svg" width="40" alt="PrefBar" /></td>
    <td><b>PrefBar</b> 🌐<br><sub>by <a href="https://github.com/X1NONs/PrefBar">X1NONs</a> &middot; <code>v0.4.2</code></sub></td>
    <td>FPS &amp; hardware HUD overlay <code>:8998</code></td>
    <td><code>prefbar</code></td>
    <td><code>WKPB00001</code> / <code>18194</code></td>
  </tr>
  <tr>
    <td><img src="./assets/cheatrunner-icon.svg" width="40" alt="CheatRunner" /></td>
    <td><b>CheatRunner</b> 🌐<br><sub>by <a href="https://github.com/notmaj0r/CheatRunner">notmaj0r</a> &middot; <code>v0.18.2</code></sub></td>
    <td>Cheat &amp; patch trainer <code>:9999</code></td>
    <td><code>cheatrunner</code></td>
    <td><code>WKCR00001</code> / <code>18195</code></td>
  </tr>
  <tr>
    <td><img src="./assets/ps5-app-dumper-icon.svg" width="40" alt="App Dumper" /></td>
    <td><b>App Dumper</b> 🌐<br><sub>by <a href="https://github.com/EchoStretch/ps5-app-dumper">EchoStretch</a> &middot; <code>v2.10</code></sub></td>
    <td>USB game dumper <code>:8081</code></td>
    <td><code>ps5-app-dumper</code></td>
    <td><code>WKAD00001</code> / <code>18196</code></td>
  </tr>
  <tr>
    <td><img src="./assets/ps4mount-icon.svg" width="40" alt="PS4Mount" /></td>
    <td><b>PS4Mount</b> 🌐<br><sub>by <a href="https://github.com/gasb07/ps4mount">gasb07</a> &middot; <code>v0.8.1</code></sub></td>
    <td>Run PS4 FPKGs from USB <code>:8770</code> (requires Nano JB)</td>
    <td><code>ps4mount</code></td>
    <td><code>WKPM00001</code> / <code>18197</code></td>
  </tr>
  <tr>
    <td><img src="./assets/disk-space-analyzer-icon.svg" width="40" alt="Disk Space Analyzer" /></td>
    <td><b>Disk Space Analyzer</b> 🌐<br><sub>by <a href="https://github.com/igorwojda/ps5-disk-space-analyzer">igorwojda</a> &middot; <code>v1.6.2</code></sub></td>
    <td>Storage analyzer <code>:8833</code></td>
    <td><code>disk-space-analyzer</code></td>
    <td><code>WKDA00001</code> / <code>18198</code></td>
  </tr>
  <tr>
    <td><img src="./assets/date-time-sync-icon.svg" width="40" alt="Date &amp; Time Sync" /></td>
    <td><b>Date &amp; Time Sync</b><br><sub>by <a href="https://github.com/kerrdec97/ps5-date-time-sync">kerrdec97</a> &middot; <code>v1.1.0</code></sub></td>
    <td>One-shot NTP clock sync</td>
    <td><code>date-time-sync</code></td>
    <td><code>WKDT00001</code> / <code>18200</code></td>
  </tr>
  <tr>
    <td><img src="./assets/ps5upload-icon.svg" width="40" alt="PS5Upload" /></td>
    <td><b>PS5Upload</b> 🌐<br><sub>by <a href="https://github.com/phantomptr/ps5upload">PhantomPtr</a> &middot; <code>v14.0.17</code></sub></td>
    <td>Transfer &amp; console suite <code>:9120</code> / Web UI <code>:9180</code></td>
    <td><code>ps5upload</code></td>
    <td><code>WKUP00001</code> / <code>18201</code></td>
  </tr>
  <tr>
    <td><img src="./assets/nexovr-icon.svg" width="40" alt="NexoVR" /></td>
    <td><b>NexoVR</b><br><sub>by <a href="https://github.com/Lilpez/NexoVR">LPZ</a> &middot; <code>v1.0.2</code></sub></td>
    <td>Play PS VR2 (and experimental PS VR1) games on Meta Quest (needs Quest APK)</td>
    <td><code>nexovr</code></td>
    <td><code>WKNV00001</code> / <code>18202</code></td>
  </tr>
  <tr>
    <td><img src="./assets/prosperostore-icon.svg" width="40" alt="ProsperoStore" /></td>
    <td><b>ProsperoStore</b><br><sub>by <a href="https://github.com/darkxex/ProsperoStore">darkxex</a> &middot; <code>v1.000.124</code></sub></td>
    <td>Native PS5 homebrew app store (works with Nano JB, or ShadowMountPlus &amp; <code>elfldr :9021</code>)</td>
    <td><code>prosperostore</code> <sub>(native PS5 ZIP)</sub></td>
    <td><code>PPSA99000</code> / <code>/data/homebrew</code></td>
  </tr>
</table>

> [!IMPORTANT]
> - Launch **PS5 Linux** and **PSWloader** only from a clean reboot, never after **kstuff-ng** in the same boot.
> - **PS4Mount** (and FPKG installs/launches) requires **Nano JB** (`kstuff-ng`) for fake PKG support. **ProsperoStore** is a native PS5 homebrew package extracted directly to `/data/homebrew/PPSA99000` (`0777`) and works out of the box with **Nano JB** (which bundles **ShadowMountPlus** `1.7beta4+` and a hardened loopback **ELF Loader** on `127.0.0.1:9021`), or with standalone **ShadowMountPlus** + **ELF Loader** (`:9021`). Every other Media-tab shortcut runs standalone.

### Nano JB

**Nano JB** (`WKKS00001`) is an all-in-one jailbreak shortcut (`kstuff-ng` + `ShadowMountPlus` + `nanoDNS` + hardened loopback `elfldr` on `127.0.0.1:9021`) maintained in **[victorgmbraga/ps5-nano-jb](https://github.com/victorgmbraga/ps5-nano-jb)**. It sits in the first slot of the **Games** tab, hides itself in RAM after launch, and sets the console DNS to `127.0.0.1` for `nanoDNS` automatically. Installing it also installs **Nano Store** (`WKMG00001`) if it is missing or outdated.

Install or update it in any of these ways:

- inside **Nano Store**, which reads `ps5-nano-jb`'s `manifest.json` alongside this repo's and always offers the latest release;
- through the PS5's **User's Guide**, with DNS set to the public closed DNS `147.224.218.57` (installs **Nano JB** and **Nano Store** in one go);
- by sending `nano-jb_vN.elf` from [ps5-nano-jb Releases](https://github.com/victorgmbraga/ps5-nano-jb/releases).

## Setup

You need an existing jailbreak and payload loader (e.g. `elfldr`) to send the first ELF.

### Option A: Nano Store *(recommended: install and update on the console)*

1. Download from [Releases](https://github.com/victorgmbraga/ps5-nano-store/releases) either:
   - `nano-store-shortcut_vN.elf`: installs the permanent **Nano Store** tile (`WKMG00001`, Media tab) so you can open it later without a PC. It cleanly replaces any previous **Nano Manager** tile.
   - `nano-store_vN.elf`: runs **Nano Store** once without installing anything.
2. Send it to the PS5 with your payload loader.
3. Open **Nano Store** (`http://127.0.0.1:18199/`). It fetches `manifest.json` from both [ps5-nano-jb](https://github.com/victorgmbraga/ps5-nano-jb) and `ps5-nano-store` over verified HTTPS and scans installed shortcuts under `/user/app/`. Then:
   - **Install Selected:** installs **Nano JB** and/or any Media-tab utilities you selected.
   - **Update Installed:** updates every installed shortcut to its repo's latest release, including legacy `ps5-nano-loader` / **Nano Manager** and retired `kstuff-*` variant installs.
   - To uninstall any app later, delete it directly from the PS5 homescreen.
4. Changes apply immediately: **Nano Store** clears `NPXS40002`'s query cache, reloads the homescreen in place, shows a PS5 completion notification, and stays closed on the homescreen. If a firmware doesn't support the in-place reload, reboot once.

### Option B: Single shortcut installer *(offline)*

1. Download a `nano-store-<profile>_v<ver>.elf` (e.g. `nano-store-elfldr_v0.28.elf`) from the [`catalog`](https://github.com/victorgmbraga/ps5-nano-store/releases/tag/catalog) release, or `nano-jb_vN.elf` from [ps5-nano-jb Releases](https://github.com/victorgmbraga/ps5-nano-jb/releases).
2. Send it to the PS5 with your payload loader.
3. The installer silently opens the browser to cache the homescreen page, registers the shortcut, closes the browser, and exits.
4. **Reboot once**, then launch the shortcut from the homescreen.

## Usage

Launch the shortcut from the homescreen: **Games** tab for **Nano JB**, **Media** tab for everything else. The browser stays blank on purpose while the embedded payload starts, then either returns to Home or opens the app's Web UI (🌐 apps). There is no `autoload.txt` or runtime payload configuration.

If you need Payload Manager, `autoload.txt`, or a PC-hosted first install, use [itsPLK/ps5-webkit-autoloader](https://github.com/itsPLK/ps5-webkit-autoloader).

## Security

- The installer and **Nano Store** HTTP servers bind only to `127.0.0.1` and use an origin allow-list instead of `*` CORS.
- Mutating routes require `POST` plus the `X-WKALI-Request: 1` header.
- **Nano Store** downloads only over verified HTTPS (`libcurl` + `mbedTLS` + embedded Mozilla CA bundle), restricts shortcut installer ELFs to `victorgmbraga/ps5-nano-store` and `victorgmbraga/ps5-nano-jb` GitHub Releases (capped at 32 MiB), restricts native `homebrew_zip` packages to their pinned GitHub release URLs (capped at 256 MiB, extracted with path/symlink/CRC-32 guards exclusively into `/data/homebrew/<TITLE_ID>`), and verifies SHA-256 before executing or unpacking anything.
- WebKit self-heal closes `SceNKWebProcess` first, then removes only the active shortcut's loopback origin (`http_127.0.0.1_<port>`) from `ApplicationCache.db`. It never follows symlinks, rejects over-long paths, and leaves other shortcuts' AppCaches and cookies untouched.
- The `/logs` stream and `/version` endpoint were removed.

## FAQ

<details>
<summary><b>How do I migrate from ps5-nano-loader / Nano Manager?</b></summary>

Send `nano-store-shortcut_vN.elf` (or `nano-store_vN.elf`) once via `elfldr`. **Nano Store** keeps **Nano Manager**'s Title ID (`WKMG00001`) and port (`:18191`), so it replaces the tile without duplicating icons. Then click **Update Installed** to move your other shortcuts to `ps5-nano-store` and `ps5-nano-jb`.
</details>

<details>
<summary><b>What if the AppCache download is corrupted during install?</b></summary>

The installer self-heals once, silently (`?retry=1` loop guard): it closes the browser, clears only the active shortcut's origin (`http_127.0.0.1_<port>`) from `ApplicationCache.db`, and retries. Other shortcuts and cookies are untouched. Only if SQLite reports database corruption does it fall back to resetting `ApplicationCache.db*`.
</details>

<details>
<summary><b>How are payload versions and the catalog managed?</b></summary>

Each utility profile in `profiles/*.json` pins an exact upstream release tag and SHA-256 digest, checked daily in CI by `tools/apply_updates.py` (using `tools/check_updates.py`). Utility shortcuts are released separately from **Nano Store**:

- Changing or adding a profile (`profiles/*.json`) or its icon (`assets/*.svg`) triggers `.github/workflows/catalog.yml`. It rebuilds **only** the affected apps with their own upstream version (e.g. `nano-store-elfldr_v0.28.elf`), merges `manifest.json` and `icons.json` into the [`catalog`](https://github.com/victorgmbraga/ps5-nano-store/releases/tag/catalog) release, and deletes superseded ELFs, **without** a new `vN` Store release.
- New Store releases (`v3`, `v4`, …) happen only when Store code/UI (`store/`, `frontend/store/`) or the shared installer/launcher engine changes. Engine changes rebuild the catalog ELFs while keeping per-app versions; **Nano Store** detects these rebuilds through the ELF SHA-256 recorded in `nano_meta.txt`.
</details>

## For Developers

To create or test standalone JavaScript WebKit payloads over the network (port `9027`), see [ps5-webkit-remote-loader](https://github.com/itsPLK/ps5-webkit-remote-loader), which this project builds on. For Wobkot/Relapse staging, the two-stage `SceRedisServer` bootstrapper + disposable `runner.elf`, the `SceShellCore` RAM guard, the AppCache cleaner, and the **Nano Store** internals, see [ARCHITECTURE.md](ARCHITECTURE.md).

### Building

```sh
git clone --recurse-submodules https://github.com/victorgmbraga/ps5-nano-store.git
```

`./build_release.sh` builds inside **Docker** or **rootless Podman**, creating the `ps5-nano-store-sdk` image (from `Dockerfile.sdk`) on first run:

```sh
./build_release.sh                       # default: Nano Store shortcut installer (nano-store-shortcut_v*.elf)
PROFILE=store ./build_release.sh         # standalone Nano Store (nano-store_v*.elf)
PROFILE=ps5-linux ./build_release.sh     # a specific utility profile
PROFILE=elfldr BUILD_TYPE=stable CUSTOM_VERSION=custom ./build_release.sh   # version/behavior overrides
```

| Command | What it does |
|---|---|
| `make test` | All offline Python and Node.js suites: profiles, modular staging, HTTP policy, WebKit cleaner, browser close, duplicate suppression, `SceShellCore` guard, `SceShellUI` hide, home placement, release manifest, Store C modules, installer & runner flows |
| `make test-native` | Stubbed native installer helper tests |
| `make all` / `make store` / `make page` | Build on the host; needs a local [ps5-payload-sdk](https://github.com/ps5-payload-dev/sdk) via `PS5_PAYLOAD_SDK` or `/opt/ps5-payload-sdk` |
| `make dev` | Serve the built homescreen page at `http://127.0.0.1:8123` for preview |
| `python3 tools/check_updates.py` | Check GitHub for newer upstream releases of all pinned profiles |

### Custom profiles

Each `profiles/<name>.json` defines one independent homescreen shortcut: **Title ID**, **loopback port** (required for an isolated HTML5 AppCache), **display name**, **icon** (SVG, or a `512×512` 8-bit non-interlaced RGB/RGBA PNG), and **embedded ELF** (pinned GitHub release or local file):

```json
{
  "id": "klogsrv",
  "app_name": "Kernel Log",
  "title_id": "WKKL00001",
  "port": 18203,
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

- **Local ELF:** replace `repo`/`tag`/`asset` with `"path": "local/my-payload.elf"` (optional `"sha256"`).
- **Multiple payloads:** replace `"payload": { ... }` with `"payloads": [ { ... }, { ... } ]` (up to 8, run in order). Each is stored raw-DEFLATE compressed in `runner.elf`, inflated one at a time via `puff()`, and accepts `"deduplicate"`, `"retry_on_early_exit"`, `"verify_ms"`, `"delay_after_ms"`, and `"required"`.
- **Optional homescreen behavior:**
  - `"hide_after_launch": true`: hide the shortcut in `SceShellUI` RAM after a confirmed launch, until reboot.
  - `"display_location": 138` + `"sort_priority": 50`: place it in the first slot of the **Games** tab.
  - `"web_ui": { "port": 8888, "path": "/", "probe_path": "/icon0.png", "auto_open": true }`: enable the single-shortcut Web UI fast path.
  - `"suppress_app_ids": ["FMGR88888"]`: stop unmodified upstream daemons from installing a duplicate tile.
- **Reserved Title IDs and ports:** upstream `WKAL00001`/`18181`, remote-loader `WKRL00001`/`18180`, **Nano JB** `WKKS00001`/`18182`, the Store HTTP port `18199`, and every Title ID and port in the [table above](#included-shortcuts) (`18183`–`18202`).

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
* The authors of every bundled app, listed in the [table above](#included-shortcuts).
* See [ps5-webkit-remote-loader](https://github.com/itsPLK/ps5-webkit-remote-loader) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for runtime, toolchain, and third-party license notices.
* Everyone else contributing to the PS5 homebrew scene.

## Disclaimer

This tool is provided as-is for research and development purposes only. Use at your own risk. The developers are not responsible for any damage, data loss, or consequences resulting from the use of this software.

## License

GPL-3.0 — see [LICENSE](LICENSE). Bundled payload licenses and required notices (including the `PolyForm-Noncommercial-1.0.0` notice for `PSWloader`) are in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

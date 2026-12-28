#!/usr/bin/env python3
"""Verify build profile validation, isolation, and multi-shortcut generation."""

import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
TOOLS = os.path.join(ROOT, "tools")
LOADER = os.path.join(ROOT, "third_party", "ps5-webkit-remote-loader")
sys.path.insert(0, TOOLS)

import apply_updates
import check_updates
import gen_version
import profile_config


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def expect_profile_error(fn, label):
    try:
        fn()
    except profile_config.ProfileError:
        return
    raise AssertionError(f"Expected ProfileError for {label}")


def main():
    # 1. Checked-in profiles must validate cleanly and avoid upstream/Nano JB collisions.
    checked_in = profile_config.validate_all_profiles()
    checked_in_by_id = {p["id"]: p for p in checked_in}
    checked_in_ids = set(checked_in_by_id)
    required_ids = {
        "pswloader",
        "ps5-linux",
        "elfldr",
        "ftpsrv",
        "websrv",
        "ps5-smbd",
        "web-file-manager",
        "ps5save",
        "pkg-manager",
        "garlic-savemgr",
        "prefbar",
        "cheatrunner",
        "ps5-app-dumper",
        "ps4mount",
        "disk-space-analyzer",
        "date-time-sync",
        "ps5upload",
        "nexovr",
        "prosperostore",
        "nano-store",
    }
    require(
        required_ids.issubset(checked_in_ids),
        f"missing expected checked-in profiles: {sorted(required_ids - checked_in_ids)}",
    )
    for prof in checked_in:
        if prof.get("kind", "shortcut") == "homebrew_zip":
            require(prof["port"] == 0, f"homebrew_zip profile {prof['id']} must have port 0")
            require(bool(prof["app_version"]), f"homebrew_zip profile {prof['id']} must define an app_version")
            require(bool(prof["package"].get("sha256")), f"homebrew_zip profile {prof['id']} must pin package.sha256")
            continue
        require(prof["port"] != 18199, f"profile {prof['id']} AppCache port collides with Nano Store UI :18199")
        if prof["id"] != "nano-store":
            require(bool(prof["app_version"]), f"utility profile {prof['id']} must define an app_version")
            for item in prof["payloads"]:
                require(bool(item.get("sha256")), f"utility profile {prof['id']} payload must pin sha256")

    default = profile_config.load_profile(env={})
    require(default["id"] == "nano-store", f"expected default profile nano-store, got {default['id']}")

    psw = profile_config.load_profile("pswloader", env={})
    require(psw["display_location"] is None, "pswloader should use default display_location")
    require(psw["sort_priority"] is None, "pswloader should use default sort_priority")
    require(psw["hide_after_launch"] is False, "pswloader should not hide after launch")
    require(psw["app_name"] == "PSWloader", f"unexpected app_name: {psw['app_name']}")
    require(psw["title_id"] == "WKPW00001", f"unexpected title_id: {psw['title_id']}")
    require(psw["port"] == 18183, f"unexpected port: {psw['port']}")
    require(psw["thread_name"] == "wkpw.elf", f"unexpected thread_name: {psw['thread_name']}")
    require(psw["elf_prefix"] == "nano-store-pswloader", f"unexpected elf_prefix: {psw['elf_prefix']}")
    require(psw["payload"]["repo"] == "mr-Native/PSWloader", "unexpected pswloader repo")

    linux = profile_config.load_profile("ps5-linux", env={})
    require(linux["display_location"] is None, "ps5-linux should use default display_location")
    require(linux["sort_priority"] is None, "ps5-linux should use default sort_priority")
    require(linux["hide_after_launch"] is False, "ps5-linux should not hide after launch")
    require(linux["app_name"] == "PS5 Linux", f"unexpected app_name: {linux['app_name']}")
    require(linux["title_id"] == "WKLN00001", f"unexpected title_id: {linux['title_id']}")
    require(linux["port"] == 18184, f"unexpected port: {linux['port']}")
    require(linux["thread_name"] == "wkln.elf", f"unexpected thread_name: {linux['thread_name']}")
    require(linux["elf_prefix"] == "nano-store-ps5-linux", f"unexpected elf_prefix: {linux['elf_prefix']}")
    require(linux["payload"]["repo"] == "VivaLaVent/ps5-bazzite-deck", "unexpected ps5-linux repo")

    elfldr = profile_config.load_profile("elfldr", env={})
    require(elfldr["display_location"] is None, "elfldr should use default display_location")
    require(elfldr["sort_priority"] is None, "elfldr should use default sort_priority")
    require(elfldr["hide_after_launch"] is False, "elfldr should not hide after launch")
    require(elfldr["app_name"] == "ELF Loader", f"unexpected app_name: {elfldr['app_name']}")
    require(elfldr["title_id"] == "WKEL00001", f"unexpected title_id: {elfldr['title_id']}")
    require(elfldr["port"] == 18185, f"unexpected port: {elfldr['port']}")
    require(elfldr["thread_name"] == "wkel.elf", f"unexpected thread_name: {elfldr['thread_name']}")
    require(elfldr["elf_prefix"] == "nano-store-elfldr", f"unexpected elf_prefix: {elfldr['elf_prefix']}")
    require(elfldr["payload"]["repo"] == "ps5-payload-dev/elfldr", "unexpected elfldr repo")
    require(elfldr["payload"]["deduplicate"] is False, "elfldr should allow socksrv self-replacement")

    ftpsrv = profile_config.load_profile("ftpsrv", env={})
    require(ftpsrv["app_name"] == "FTP Server", f"unexpected app_name: {ftpsrv['app_name']}")
    require(ftpsrv["title_id"] == "WKFT00001" and ftpsrv["port"] == 18186, "unexpected ftpsrv identity")
    require(ftpsrv["elf_prefix"] == "nano-store-ftpsrv", f"unexpected elf_prefix: {ftpsrv['elf_prefix']}")
    require(ftpsrv["payload"]["repo"] == "ps5-payload-dev/ftpsrv", "unexpected ftpsrv repo")

    websrv = profile_config.load_profile("websrv", env={})
    require(websrv["app_name"] == "Web Server", f"unexpected app_name: {websrv['app_name']}")
    require(websrv["title_id"] == "WKWS00001" and websrv["port"] == 18187, "unexpected websrv identity")
    require(websrv["elf_prefix"] == "nano-store-websrv", f"unexpected elf_prefix: {websrv['elf_prefix']}")
    require(websrv["payload"]["repo"] == "ps5-payload-dev/websrv", "unexpected websrv repo")
    require(websrv["web_ui"] and websrv["web_ui"]["port"] == 8080 and websrv["web_ui"]["auto_open"] is True,
            "websrv must configure web_ui on :8080 with auto_open")
    require(websrv["suppress_app_ids"] == ["FAKE00000"], "websrv must suppress duplicate FAKE00000 shortcut")

    smbd = profile_config.load_profile("ps5-smbd", env={})
    require(smbd["app_name"] == "SMB Server", f"unexpected app_name: {smbd['app_name']}")
    require(smbd["title_id"] == "WKSM00001" and smbd["port"] == 18188, "unexpected ps5-smbd identity")
    require(smbd["elf_prefix"] == "nano-store-ps5-smbd", f"unexpected elf_prefix: {smbd['elf_prefix']}")
    require(smbd["payload"]["repo"] == "Marice/ps5-smbd", "unexpected ps5-smbd repo")

    wfm = profile_config.load_profile("web-file-manager", env={})
    require(wfm["app_name"] == "File Manager", f"unexpected app_name: {wfm['app_name']}")
    require(wfm["title_id"] == "WKFM00001" and wfm["port"] == 18189, "unexpected web-file-manager identity")
    require(wfm["elf_prefix"] == "nano-store-web-file-manager", f"unexpected elf_prefix: {wfm['elf_prefix']}")
    require(wfm["payload"]["repo"] == "owendswang/ps5-web-file-manager", "unexpected web-file-manager repo")
    require(
        wfm["web_ui"]
        and wfm["web_ui"]["port"] == 8888
        and wfm["web_ui"]["probe_url"] == "http://127.0.0.1:8888/icon0.png"
        and wfm["web_ui"]["auto_open"] is True,
        "web-file-manager must configure web_ui on :8888 with auto_open",
    )
    require(wfm["suppress_app_ids"] == ["FMGR88888"], "web-file-manager must suppress duplicate FMGR88888 shortcut")

    ps5save = profile_config.load_profile("ps5save", env={})
    require(ps5save["app_name"] == "PS5Save", f"unexpected app_name: {ps5save['app_name']}")
    require(ps5save["title_id"] == "WKSV00001" and ps5save["port"] == 18190, "unexpected ps5save identity")
    require(ps5save["elf_prefix"] == "nano-store-ps5save", f"unexpected elf_prefix: {ps5save['elf_prefix']}")
    require(ps5save["payload"]["repo"] == "heni0xyz/PS5Save", "unexpected ps5save repo")

    pkgm = profile_config.load_profile("pkg-manager", env={})
    require(pkgm["title_id"] == "WKPK00001" and pkgm["port"] == 18192, "unexpected pkg-manager identity")
    require(pkgm["payload"]["process_name"] == "pkgmgr.elf", "unexpected pkg-manager process_name")
    require(pkgm["web_ui"] and pkgm["web_ui"]["port"] == 8844 and pkgm["web_ui"]["auto_open"] is True,
            "pkg-manager must configure web_ui on :8844 with auto_open")
    require(pkgm["suppress_app_ids"] == ["PKGM00001"], "pkg-manager must suppress duplicate PKGM00001 shortcut")

    gsm = profile_config.load_profile("garlic-savemgr", env={})
    require(gsm["title_id"] == "WKGS00001" and gsm["port"] == 18193, "unexpected garlic-savemgr identity")
    require(gsm["web_ui"] and gsm["web_ui"]["port"] == 8082 and gsm["web_ui"]["auto_open"] is True,
            "garlic-savemgr must configure web_ui on :8082 with auto_open")

    pb = profile_config.load_profile("prefbar", env={})
    require(pb["title_id"] == "WKPB00001" and pb["port"] == 18194, "unexpected prefbar identity")
    require(pb["payload"]["process_name"] == "PrefBar.elf", "unexpected prefbar process_name")
    require(pb["web_ui"] and pb["web_ui"]["port"] == 8998 and pb["web_ui"]["auto_open"] is True,
            "prefbar must configure web_ui on :8998 with auto_open")
    require(pb["suppress_app_ids"] == ["PREF00001"], "prefbar must suppress duplicate PREF00001 shortcut")

    cr = profile_config.load_profile("cheatrunner", env={})
    require(cr["title_id"] == "WKCR00001" and cr["port"] == 18195, "unexpected cheatrunner identity")
    require(cr["payload"]["process_name"] == "CheatRunner.elf", "unexpected cheatrunner process_name")
    require(cr["web_ui"] and cr["web_ui"]["port"] == 9999 and cr["web_ui"]["auto_open"] is True,
            "cheatrunner must configure web_ui on :9999 with auto_open")
    require(cr["suppress_app_ids"] == ["CHTR09999"], "cheatrunner must suppress duplicate CHTR09999 shortcut")

    ad = profile_config.load_profile("ps5-app-dumper", env={})
    require(ad["title_id"] == "WKAD00001" and ad["port"] == 18196, "unexpected ps5-app-dumper identity")
    require(ad["web_ui"] and ad["web_ui"]["port"] == 8081 and ad["web_ui"]["auto_open"] is True,
            "ps5-app-dumper must configure web_ui on :8081 with auto_open")
    require(ad["suppress_app_ids"] == ["APDU00001"], "ps5-app-dumper must suppress duplicate APDU00001 shortcut")

    p4m = profile_config.load_profile("ps4mount", env={})
    require(p4m["title_id"] == "WKPM00001" and p4m["port"] == 18197, "unexpected ps4mount identity")
    require(p4m["web_ui"] and p4m["web_ui"]["port"] == 8770 and p4m["web_ui"]["auto_open"] is True,
            "ps4mount must configure web_ui on :8770 with auto_open")
    require(p4m["suppress_app_ids"] == ["PMNT00001"], "ps4mount must suppress duplicate PMNT00001 shortcut")

    dsa = profile_config.load_profile("disk-space-analyzer", env={})
    require(dsa["title_id"] == "WKDA00001" and dsa["port"] == 18198, "unexpected disk-space-analyzer identity")
    require(dsa["payload"]["process_name"] == "disk-space-an.elf", "unexpected disk-space-analyzer process_name")
    require(dsa["web_ui"] and dsa["web_ui"]["port"] == 8833 and dsa["web_ui"]["auto_open"] is True,
            "disk-space-analyzer must configure web_ui on :8833 with auto_open")
    require(dsa["suppress_app_ids"] == ["DSAN00002"], "disk-space-analyzer must suppress duplicate DSAN00002 shortcut")

    dts = profile_config.load_profile("date-time-sync", env={})
    require(dts["title_id"] == "WKDT00001" and dts["port"] == 18200, "unexpected date-time-sync identity")
    require(dts["web_ui"] is None, "date-time-sync is one-shot and should not configure web_ui")

    ps5up = profile_config.load_profile("ps5upload", env={})
    require(ps5up["title_id"] == "WKUP00001" and ps5up["port"] == 18201, "unexpected ps5upload identity")
    require(ps5up["author"] == "PhantomPtr", f"unexpected ps5upload author: {ps5up['author']}")
    require(ps5up["payload"]["process_name"] == "ps5upload.elf", "unexpected ps5upload process_name")
    require(ps5up["web_ui"] and ps5up["web_ui"]["port"] == 9180 and ps5up["web_ui"]["auto_open"] is True,
            "ps5upload must configure web_ui on :9180 with auto_open")
    require(ps5up["suppress_app_ids"] == ["PSUP00001"], "ps5upload must suppress duplicate PSUP00001 shortcut")

    nv = profile_config.load_profile("nexovr", env={})
    require(nv["app_name"] == "NexoVR", f"unexpected nexovr app_name: {nv['app_name']}")
    require(nv["title_id"] == "WKNV00001" and nv["port"] == 18202, "unexpected nexovr identity")
    require(nv["thread_name"] == "wknv.elf", f"unexpected nexovr thread_name: {nv['thread_name']}")
    require(nv["elf_prefix"] == "nano-store-nexovr", f"unexpected nexovr elf_prefix: {nv['elf_prefix']}")
    require(nv["author"] == "LPZ", f"unexpected nexovr author: {nv['author']}")
    require(nv["payload"]["repo"] == "Lilpez/NexoVR", "unexpected nexovr repo")
    require(nv["payload"]["asset"] == "NexoVR-PS5.elf", "unexpected nexovr asset")
    require(nv["payload"]["process_name"] == "nexovr.elf", "unexpected nexovr process_name")
    require(nv["web_ui"] is None, "nexovr is a resident VR daemon and should not configure web_ui")
    require(nv["suppress_app_ids"] == [], "nexovr should not suppress any external Title ID")

    pstore = profile_config.load_profile("prosperostore", env={})
    require(pstore["kind"] == "homebrew_zip", f"unexpected prosperostore kind: {pstore['kind']}")
    require(pstore["title_id"] == "PPSA99000" and pstore["port"] == 0, "unexpected prosperostore identity")
    require(pstore["author"] == "darkxex", f"unexpected prosperostore author: {pstore['author']}")
    require(pstore["placement"] == "games", "prosperostore must target games placement")
    require(pstore["package"]["repo"] == "darkxex/ProsperoStore", "unexpected prosperostore repo")
    require(pstore["package"]["asset"] == "PPSA99000.zip", "unexpected prosperostore asset")
    require(pstore["package"]["install_dir"] == "/data/homebrew/PPSA99000", "unexpected prosperostore install_dir")
    require(pstore["package"]["zip_root"] == "PPSA99000", "unexpected prosperostore zip_root")
    expect_profile_error(lambda: profile_config.header_text(pstore), "header_text on homebrew_zip profile")
    expect_profile_error(lambda: profile_config.make_vars_text(pstore), "make_vars_text on homebrew_zip profile")

    ns = profile_config.load_profile("nano-store", env={})
    require(ns["app_name"] == "Nano Store", f"unexpected app_name: {ns['app_name']}")
    require(ns["app_version"] == "", f"nano-store should use Store release version, got {ns['app_version']!r}")
    require(ns["title_id"] == "WKMG00001" and ns["port"] == 18191, "unexpected nano-store identity")
    require(ns["thread_name"] == "wkmn.elf", f"unexpected thread_name: {ns['thread_name']}")
    require(ns["elf_prefix"] == "nano-store-shortcut", f"unexpected elf_prefix: {ns['elf_prefix']}")
    require(ns["payload"]["source"] == "local", "nano-store must embed built store.elf locally")
    require(ns["payload"]["process_name"] == "wkmg.elf", "unexpected nano-store process_name")
    require(ns["payload"]["deduplicate"] is False, "nano-store must allow store self-replacement")
    require(
        ns["web_ui"]
        and ns["web_ui"]["port"] == 18199
        and ns["web_ui"]["probe_url"] == "http://127.0.0.1:18199/api/status"
        and ns["web_ui"]["auto_open"] is False,
        "nano-store must configure fast-path web_ui routing on :18199 without duplicate auto_open",
    )
    require(ns["suppress_app_ids"] == [], "nano-store should not suppress any external Title ID")

    # PAYLOAD_TAG override drops the old pinned SHA-256 unless explicitly provided,
    # and placement/auto-hide env overrides apply cleanly.
    overridden = profile_config.load_profile(
        "elfldr",
        env={"PAYLOAD_TAG": "v9.99", "HIDE_AFTER_LAUNCH": "1", "DISPLAY_LOCATION": "138", "SORT_PRIORITY": "50"},
    )
    require(overridden["payload"]["tag"] == "v9.99", "PAYLOAD_TAG override failed")
    require(overridden["payload"]["sha256"] == "", "stale SHA-256 must be cleared on tag override")
    require(overridden["hide_after_launch"] is True, "HIDE_AFTER_LAUNCH=1 env override failed")
    require(overridden["display_location"] == 138, "DISPLAY_LOCATION=138 env override failed")
    require(overridden["sort_priority"] == 50, "SORT_PRIORITY=50 env override failed")

    # Verify displayLocation is emitted in param.json when enabled
    games_param = json.loads(gen_version.render_param_json(overridden, {"title": "0.9.1", "custom": ""}).decode("utf-8"))
    require(games_param.get("displayLocation") == 138, "param.json must set displayLocation=138 when configured")
    require(games_param.get("applicationCategoryType") == 65536, "param.json must keep applicationCategoryType=65536")

    with tempfile.TemporaryDirectory(prefix="wkal-profiles-") as tmp:
        # 2. Custom local-payload profile end-to-end (header, param.json, deps, page, registry).
        payload_bytes = b"\x7fELFdummy-custom-payload"
        payload_sha = hashlib.sha256(payload_bytes).hexdigest()
        local_payload = os.path.join(tmp, "ftpsrv.elf")
        with open(local_payload, "wb") as f:
            f.write(payload_bytes)

        custom_profile_path = os.path.join(tmp, "ftpsrv.json")
        custom_data = {
            "id": "ftpsrv",
            "app_name": "FTP & Tools '26",
            "title_id": "WKFT00001",
            "port": 19183,
            "thread_name": "wkft.elf",
            "icon": "assets/icon.svg",
            "web_ui": {
                "port": 19888,
                "path": "/",
                "probe_path": "/health",
                "auto_open": True,
            },
            "suppress_app_ids": ["FMGR88888"],
            "payload": {
                "name": "ftpsrv",
                "process_name": "ftpsrv.elf",
                "path": local_payload,
                "sha256": payload_sha,
                "deduplicate": False,
            },
        }
        with open(custom_profile_path, "w", encoding="utf-8") as f:
            json.dump(custom_data, f)

        custom = profile_config.load_profile(custom_profile_path, env={})
        require(custom["id"] == "ftpsrv", "custom id mismatch")
        require(custom["port"] == 19183, "custom port mismatch")
        require(custom["launcher_name"] == "ftpsrv-launcher.elf", "custom launcher_name mismatch")
        require(custom["payload"]["source"] == "local", "expected local payload source")
        require(custom["payload"]["deduplicate"] is False, "expected deduplicate=False")

        # Generated C profile header and Make vars
        header_path = os.path.join(tmp, "wkali_profile.h")
        changed = profile_config.sync_profile_header(custom, dest=header_path)
        require(changed is True, "first sync_profile_header should write file")
        require(
            profile_config.sync_profile_header(custom, dest=header_path) is False,
            "second sync_profile_header should be a no-op",
        )
        mk_path = os.path.join(tmp, "profile.mk")
        require(profile_config.sync_make_vars(custom, dest=mk_path) is True, "first sync_make_vars should write")
        require(profile_config.sync_make_vars(custom, dest=mk_path) is False, "second sync_make_vars should be no-op")
        with open(mk_path, encoding="utf-8") as f:
            mk_txt = f.read()
        require("PROFILE_ID := ftpsrv\n" in mk_txt, "PROFILE_ID missing in profile.mk")
        require("PAYLOAD_BINS :=" in mk_txt, "PAYLOAD_BINS missing in profile.mk")
        require("PAYLOAD_DEPS_STAMP :=" in mk_txt, "PAYLOAD_DEPS_STAMP missing in profile.mk")
        require("PAYLOAD_LAUNCHER_NAME := ftpsrv-launcher.elf\n" in mk_txt, "PAYLOAD_LAUNCHER_NAME missing in profile.mk")
        with open(header_path, encoding="utf-8") as f:
            hdr = f.read()
        for snippet in (
            '#define WKAL_PROFILE_ID "ftpsrv"',
            '#define WKAL_APP_NAME "FTP & Tools \'26"',
            '#define WKAL_TITLE_ID "WKFT00001"',
            "#define WKALI_PORT 19183",
            '#define WKALI_THREAD_NAME "wkft.elf"',
            '#define WKAL_PAYLOAD_NAME "ftpsrv"',
            '#define WKAL_PAYLOAD_PROCESS_NAME "ftpsrv.elf"',
            "#define WKAL_PAYLOAD_DEDUP 0",
            "#define WKAL_PAYLOAD_COUNT 1",
            "#define WKAL_DISPLAY_LOCATION 0",
            "#define WKAL_SORT_PRIORITY 0",
            "#define WKAL_HIDE_AFTER_LAUNCH 0",
            "#define WKAL_WEB_UI_PORT 19888",
            '#define WKAL_WEB_UI_URL "http://127.0.0.1:19888/"',
            "#define WKAL_WEB_UI_AUTO_OPEN 1",
            "#define WKAL_HAS_SUPPRESS_APP_IDS 1",
            '#define WKAL_SUPPRESS_APP_IDS "FMGR88888"',
        ):
            require(snippet in hdr, f"missing in generated wkali_profile.h: {snippet}")

        # Generated param.json (no base version in homescreen menu title)
        param_bytes = gen_version.render_param_json(custom, {"title": "0.9.1", "custom": ""})
        param = json.loads(param_bytes.decode("utf-8"))
        require(param["titleId"] == "WKFT00001", "param.json titleId mismatch")
        require("displayLocation" not in param, "default custom param.json must omit displayLocation")
        require(
            param["deeplinkUri"] == "http://127.0.0.1:19183/app/index.html",
            "param.json deeplinkUri mismatch",
        )
        require(
            param["localizedParameters"]["en-US"]["titleName"] == "FTP & Tools '26",
            "param.json titleName must omit base version",
        )
        param_custom = json.loads(
            gen_version.render_param_json(custom, {"title": "0.9.1-test", "custom": "test"}).decode("utf-8")
        )
        require(
            param_custom["localizedParameters"]["en-US"]["titleName"] == "FTP & Tools '26 (test)",
            "param.json titleName should keep explicit custom suffix without base version",
        )

        # download_deps.sh local payload verification (good and bad SHA-256)
        env = os.environ.copy()
        env["PROFILE"] = custom_profile_path
        subprocess.run(["bash", os.path.join(TOOLS, "download_deps.sh")], cwd=ROOT, env=env, check=True)

        bad_env = env.copy()
        bad_env["PAYLOAD_SHA256"] = "0" * 64
        bad_run = subprocess.run(
            ["bash", os.path.join(TOOLS, "download_deps.sh")],
            cwd=ROOT,
            env=bad_env,
            capture_output=True,
            text=True,
        )
        require(bad_run.returncode != 0, "download_deps.sh must reject mismatched local payload SHA-256")

        # Modular page + file registry generation with custom profile
        page_dir = os.path.join(tmp, "page")
        launcher_dummy = os.path.join(tmp, "ftpsrv-launcher.elf")
        with open(launcher_dummy, "wb") as f:
            f.write(b"\x7fELFlauncher")
        subprocess.run(
            [
                sys.executable,
                os.path.join(TOOLS, "build_modular_page.py"),
                "--output-dir", page_dir,
                "--loader-dir", LOADER,
                "--version", "0.9.1-test",
                "--build-time", "2026-12-17 UTC",
                "--profile", custom_profile_path,
                "--elfldr-bin", launcher_dummy,
            ],
            cwd=ROOT,
            check=True,
        )
        with open(os.path.join(page_dir, "index.html"), encoding="utf-8") as f:
            page_html = f.read()
        require("FTP &amp; Tools &#x27;26 v0.9.1-test" in page_html, "HTML title not escaped properly")
        require('appName: "FTP & Tools \'26"' in page_html, "JS appName missing in autoloader index")
        require('payloadName: "ftpsrv"' in page_html, "JS payloadName missing in autoloader index")
        require('ELFLDR_ELF: "shared/ftpsrv-launcher.elf"' in page_html, "custom launcher filename missing")
        require('webUiUrl: "http://127.0.0.1:19888/"' in page_html, "webUiUrl missing in autoloader index")
        require('webUiProbeUrl: "http://127.0.0.1:19888/health"' in page_html, "webUiProbeUrl missing in autoloader index")
        require("kstuff-ng" not in page_html, "kstuff-ng leaked into custom profile page")

        stage_dir = os.path.join(tmp, "dist")
        os.makedirs(os.path.join(stage_dir, "app", "0.9.1-test"))
        shutil.copy2(os.path.join(ROOT, "frontend", "installer-page", "index.html"), os.path.join(stage_dir, "index.html"))
        shutil.copy2(os.path.join(ROOT, "frontend", "pointer", "index.html"), os.path.join(stage_dir, "app", "index.html"))
        shutil.copytree(page_dir, os.path.join(stage_dir, "app", "0.9.1-test"), dirs_exist_ok=True)

        reg_env = env.copy()
        reg_env["BUILD_VERSION"] = "0.9.1-test"
        reg_h = os.path.join(tmp, "file_registry.h")
        reg_c = os.path.join(tmp, "file_registry.c")
        subprocess.run(
            [sys.executable, os.path.join(TOOLS, "gen_file_registry.py"), stage_dir, reg_h, reg_c],
            cwd=ROOT,
            env=reg_env,
            check=True,
        )
        with open(os.path.join(stage_dir, "cache.appcache"), encoding="utf-8") as f:
            manifest = f.read()
        require("# FTP & Tools '26 v0.9.1-test" in manifest, "custom app_name missing from AppCache manifest")
        require("/app/0.9.1-test/shared/ftpsrv-launcher.elf" in manifest, "custom launcher missing from manifest")
        require("\nhttp://127.0.0.1:19888/\n" in manifest, "web_ui origin missing from AppCache NETWORK section")

        # 2b. Multi-payload combo profile + variant_of validation and download_deps.sh
        payload2_bytes = b"\x7fELFdummy-second-payload"
        payload2_sha = hashlib.sha256(payload2_bytes).hexdigest()
        local_payload2 = os.path.join(tmp, "second.elf")
        with open(local_payload2, "wb") as f:
            f.write(payload2_bytes)

        combo_profile_path = os.path.join(tmp, "combo.json")
        combo_data = {
            "id": "combo-test",
            "variant_of": "ftpsrv",
            "app_name": "Combo Test",
            "title_id": "WKFT00001",
            "port": 19183,
            "thread_name": "wkft.elf",
            "icon": "assets/icon.svg",
            "payloads": [
                {
                    "name": "ftpsrv",
                    "process_name": "ftpsrv.elf",
                    "path": local_payload,
                    "sha256": payload_sha,
                    "delay_after_ms": 1200,
                },
                {
                    "name": "second",
                    "process_name": "second.elf",
                    "path": local_payload2,
                    "sha256": payload2_sha,
                    "required": False,
                },
            ],
        }
        with open(combo_profile_path, "w", encoding="utf-8") as f:
            json.dump(combo_data, f)

        combo = profile_config.load_profile(combo_profile_path, env={})
        require(len(combo["payloads"]) == 2, "expected 2 payloads in combo profile")
        require(combo["payloads"][0]["delay_after_ms"] == 1200, "combo delay_after_ms mismatch")
        require(combo["payloads"][1]["required"] is False, "combo required=False mismatch")
        combo_hdr = profile_config.header_text(combo)
        require("#define WKAL_PAYLOAD_COUNT 2\n" in combo_hdr, "WKAL_PAYLOAD_COUNT=2 missing")

        combo_env = os.environ.copy()
        combo_env["PROFILE"] = combo_profile_path
        subprocess.run(["bash", os.path.join(TOOLS, "download_deps.sh")], cwd=ROOT, env=combo_env, check=True)

        # Bad combo variants: both payload & payloads, duplicate process_name
        bad_both = os.path.join(tmp, "bad_both.json")
        with open(bad_both, "w", encoding="utf-8") as f:
            json.dump({**combo_data, "payload": combo_data["payloads"][0]}, f)
        expect_profile_error(lambda: profile_config.load_profile(bad_both, env={}), "both payload and payloads")

        bad_dup_proc = os.path.join(tmp, "bad_dup_proc.json")
        dup_combo = json.loads(json.dumps(combo_data))
        dup_combo["payloads"][1]["process_name"] = "ftpsrv.elf"
        with open(bad_dup_proc, "w", encoding="utf-8") as f:
            json.dump(dup_combo, f)
        expect_profile_error(lambda: profile_config.load_profile(bad_dup_proc, env={}), "duplicate combo process_name")

        # variant_of directory checks: valid match passes, mismatched port/missing base fails
        var_dir = os.path.join(tmp, "variants")
        os.makedirs(var_dir)
        with open(os.path.join(var_dir, "ftpsrv.json"), "w", encoding="utf-8") as f:
            json.dump(custom_data, f)
        with open(os.path.join(var_dir, "combo.json"), "w", encoding="utf-8") as f:
            json.dump(combo_data, f)
        require(len(profile_config.validate_all_profiles(var_dir)) == 2, "valid variant_of should pass")

        bad_var_port = json.loads(json.dumps(combo_data))
        bad_var_port["port"] = 19199
        with open(os.path.join(var_dir, "combo.json"), "w", encoding="utf-8") as f:
            json.dump(bad_var_port, f)
        expect_profile_error(lambda: profile_config.validate_all_profiles(var_dir), "variant_of mismatched port")

        bad_var_base = json.loads(json.dumps(combo_data))
        bad_var_base["variant_of"] = "missing-base"
        with open(os.path.join(var_dir, "combo.json"), "w", encoding="utf-8") as f:
            json.dump(bad_var_base, f)
        expect_profile_error(lambda: profile_config.validate_all_profiles(var_dir), "variant_of unknown base")

        # 3. Negative validation checks
        def write_variant(name, mutate):
            d = json.loads(json.dumps(custom_data))
            mutate(d)
            p = os.path.join(tmp, name)
            with open(p, "w", encoding="utf-8") as f:
                json.dump(d, f)
            return p

        expect_profile_error(
            lambda: profile_config.load_profile(write_variant("bad_tid.json", lambda d: d.update(title_id="bad")), env={}),
            "invalid title_id",
        )
        expect_profile_error(
            lambda: profile_config.load_profile(write_variant("bad_npxs_tid.json", lambda d: d.update(title_id="NPXS40002")), env={}),
            "system NPXS title_id on shortcut",
        )
        expect_profile_error(
            lambda: profile_config.load_profile(
                write_variant("bad_suppress_npxs.json", lambda d: d.update(suppress_app_ids=["NPXS40002"])),
                env={},
            ),
            "suppress_app_ids targeting system NPXS title_id",
        )
        expect_profile_error(
            lambda: profile_config.load_profile(
                write_variant(
                    "bad_tag_slash.json",
                    lambda d: d.update(
                        payload={
                            "name": "badtag",
                            "process_name": "badtag.elf",
                            "repo": "example/badtag",
                            "tag": "v1/../../evil",
                            "asset": "badtag.elf",
                            "sha256": "a" * 64,
                        }
                    ),
                ),
                env={},
            ),
            "slash/traversal in payload tag",
        )
        expect_profile_error(
            lambda: profile_config.load_profile(write_variant("bad_port.json", lambda d: d.update(port=80)), env={}),
            "privileged port",
        )
        expect_profile_error(
            lambda: profile_config.load_profile(write_variant("bad_thread.json", lambda d: d.update(thread_name="waytoolongthreadname.elf")), env={}),
            "overlong thread_name",
        )
        expect_profile_error(
            lambda: profile_config.load_profile(write_variant("bad_sha.json", lambda d: d["payload"].update(sha256="xyz")), env={}),
            "invalid sha256",
        )
        expect_profile_error(
            lambda: profile_config.load_profile(write_variant("bad_hide.json", lambda d: d.update(hide_after_launch="maybe")), env={}),
            "invalid hide_after_launch",
        )
        expect_profile_error(
            lambda: profile_config.load_profile(write_variant("bad_disp.json", lambda d: d.update(display_location=70000)), env={}),
            "out-of-range display_location",
        )
        expect_profile_error(
            lambda: profile_config.load_profile(write_variant("bad_sort.json", lambda d: d.update(sort_priority=1000)), env={}),
            "out-of-range sort_priority",
        )
        expect_profile_error(
            lambda: profile_config.load_profile(
                write_variant("bad_webui_same_port.json", lambda d: d.update(web_ui={"port": 19183})),
                env={},
            ),
            "web_ui port colliding with AppCache port",
        )
        expect_profile_error(
            lambda: profile_config.load_profile(
                write_variant("bad_webui_path.json", lambda d: d.update(web_ui={"port": 19888, "path": "no-slash"})),
                env={},
            ),
            "web_ui path without leading slash",
        )
        expect_profile_error(
            lambda: profile_config.load_profile(
                write_variant("bad_suppress_own.json", lambda d: d.update(suppress_app_ids=["WKFT00001"])),
                env={},
            ),
            "suppress_app_ids targeting own title_id",
        )
        expect_profile_error(
            lambda: profile_config.load_profile(
                write_variant("bad_suppress_reserved.json", lambda d: d.update(suppress_app_ids=["WKAL00001"])),
                env={},
            ),
            "suppress_app_ids targeting reserved upstream title_id",
        )
        expect_profile_error(
            lambda: profile_config.load_profile(
                write_variant(
                    "bad_zip_member_ext.json",
                    lambda d: d.update(
                        payload={
                            "name": "zip-bad",
                            "process_name": "zip.elf",
                            "repo": "example/zip-bad",
                            "tag": "v1",
                            "asset": "payload.elf",
                            "archive_member": "payload.elf",
                            "sha256": "a" * 64,
                        }
                    ),
                ),
                env={},
            ),
            "archive_member on non-zip asset",
        )
        expect_profile_error(
            lambda: profile_config.load_profile(
                write_variant(
                    "bad_zip_member_traversal.json",
                    lambda d: d.update(
                        payload={
                            "name": "zip-trav",
                            "process_name": "zip.elf",
                            "repo": "example/zip-trav",
                            "tag": "v1",
                            "asset": "payload.zip",
                            "archive_member": "../evil.elf",
                            "asset_sha256": "b" * 64,
                            "sha256": "a" * 64,
                        }
                    ),
                ),
                env={},
            ),
            "path traversal archive_member",
        )

        # Collision checks in validate_all_profiles
        col_dir = os.path.join(tmp, "collisions")
        os.makedirs(col_dir)
        upstream_collision = json.loads(json.dumps(custom_data))
        upstream_collision["title_id"] = "WKAL00001"
        with open(os.path.join(col_dir, "a.json"), "w", encoding="utf-8") as f:
            json.dump(upstream_collision, f)
        expect_profile_error(
            lambda: profile_config.validate_all_profiles(col_dir),
            "upstream title_id collision",
        )

        upstream_port_col = json.loads(json.dumps(custom_data))
        upstream_port_col["port"] = 18181
        with open(os.path.join(col_dir, "a.json"), "w", encoding="utf-8") as f:
            json.dump(upstream_port_col, f)
        expect_profile_error(
            lambda: profile_config.validate_all_profiles(col_dir),
            "upstream port collision",
        )

        # Collision with PS5 Nano JB reserved identity (WKKS00001 / 18182)
        jb_tid_col = json.loads(json.dumps(custom_data))
        jb_tid_col["title_id"] = "WKKS00001"
        with open(os.path.join(col_dir, "a.json"), "w", encoding="utf-8") as f:
            json.dump(jb_tid_col, f)
        expect_profile_error(
            lambda: profile_config.validate_all_profiles(col_dir),
            "PS5 Nano JB title_id collision",
        )

        jb_port_col = json.loads(json.dumps(custom_data))
        jb_port_col["port"] = 18182
        with open(os.path.join(col_dir, "a.json"), "w", encoding="utf-8") as f:
            json.dump(jb_port_col, f)
        expect_profile_error(
            lambda: profile_config.validate_all_profiles(col_dir),
            "PS5 Nano JB port collision",
        )

        store_port_col = json.loads(json.dumps(custom_data))
        store_port_col["port"] = 18199
        with open(os.path.join(col_dir, "a.json"), "w", encoding="utf-8") as f:
            json.dump(store_port_col, f)
        expect_profile_error(
            lambda: profile_config.validate_all_profiles(col_dir),
            "PS5 Nano Store HTTP port 18199 collision",
        )

        # Duplicate port across two profiles
        with open(os.path.join(col_dir, "a.json"), "w", encoding="utf-8") as f:
            json.dump(custom_data, f)
        second = json.loads(json.dumps(custom_data))
        second["id"] = "other"
        second["title_id"] = "WKOT00001"
        second["thread_name"] = "wkot.elf"
        with open(os.path.join(col_dir, "b.json"), "w", encoding="utf-8") as f:
            json.dump(second, f)
        expect_profile_error(
            lambda: profile_config.validate_all_profiles(col_dir),
            "duplicate port between two profiles",
        )

        # 4. PNG icon validation (512x512, 8-bit RGB/RGBA, non-interlaced)
        def write_png(name, w, h, bit_depth, color_type, interlace=0):
            p = os.path.join(tmp, name)
            ihdr = struct.pack(">IIBBBBB", w, h, bit_depth, color_type, 0, 0, interlace)
            with open(p, "wb") as f:
                f.write(b"\x89PNG\r\n\x1a\n" + struct.pack(">I4s", 13, b"IHDR") + ihdr + b"\x00\x00\x00\x00")
            return p

        good_rgba = write_png("good_rgba.png", 512, 512, 8, 6, 0)
        good_rgb = write_png("good_rgb.png", 512, 512, 8, 2, 0)
        profile_config.validate_png_icon(good_rgba)
        profile_config.validate_png_icon(good_rgb)

        bad_size = write_png("bad_size.png", 256, 256, 8, 6, 0)
        bad_pal = write_png("bad_pal.png", 512, 512, 4, 3, 0)
        bad_interlaced = write_png("bad_interlaced.png", 512, 512, 8, 6, 1)
        expect_profile_error(lambda: profile_config.validate_png_icon(bad_size), "wrong PNG dimensions")
        expect_profile_error(lambda: profile_config.validate_png_icon(bad_pal), "4-bit paletted PNG")
        expect_profile_error(lambda: profile_config.validate_png_icon(bad_interlaced), "interlaced PNG")

        # 5. Update checker matching logic (exact asset, date-stamped fallback, markdown)
        mock_releases = [
            {
                "tag_name": "v2.0",
                "draft": True,
                "html_url": "https://example.invalid/draft",
                "assets": [{"name": "kstuff.elf", "digest": "sha256:" + "a" * 64}],
            },
            {
                "tag_name": elfldr["payload"]["tag"],
                "draft": False,
                "html_url": "https://example.invalid/current",
                "published_at": "2026-12-16T00:00:00Z",
                "assets": [{"name": elfldr["payload"]["asset"], "digest": "sha256:" + elfldr["payload"]["sha256"]}],
            },
        ]
        res_same = check_updates.compare_profile_release(elfldr, mock_releases)
        require(res_same["update_available"] is False and res_same["status"] == "up-to-date", "expected up-to-date")

        mock_reused = [
            {
                "tag_name": "v3.5.99",
                "draft": False,
                "html_url": "https://example.invalid/reused-linux",
                "published_at": "2026-12-30T00:00:00Z",
                "assets": [
                    {"name": "bazzite-bootc-loader-v3.5.99.elf.sha256"},
                    {"name": "bazzite-bootc-loader-v3.5.99.elf", "digest": "sha256:" + linux["payload"]["sha256"]},
                ],
            }
        ]
        res_reused = check_updates.compare_profile_release(linux, mock_reused)
        require(res_reused["update_available"] is False and res_reused["status"] == "up-to-date", "identical binary across tags should be up-to-date")

        mock_dated = [
            {
                "tag_name": "v3.6.0",
                "draft": False,
                "html_url": "https://example.invalid/new-linux",
                "published_at": "2026-12-31T00:00:00Z",
                "assets": [
                    {"name": "bazzite-bootc-loader-v3.6.0.elf.sha256"},
                    {"name": "bazzite-bootc-loader-v3.6.0.elf", "digest": "sha256:" + "b" * 64},
                ],
            }
        ]
        res_new = check_updates.compare_profile_release(linux, mock_dated)
        require(res_new["update_available"] is True and res_new["latest_tag"] == "v3.6.0", "expected update detected")
        md = check_updates.format_markdown([res_same, res_new])
        require("Up to date" in md and "Update available" in md, "unexpected markdown output")

        # Multi-ELF release with a helper binary must still match version-stamped main ELF
        mock_wfm_update = [
            {
                "tag_name": "v1.19",
                "draft": False,
                "html_url": "https://example.invalid/wfm-v1.19",
                "published_at": "2026-12-31T00:00:00Z",
                "assets": [
                    {"name": "wfm-7zip-helper.elf", "digest": "sha256:" + "c" * 64},
                    {"name": "web-file-mgr-v1.19.elf", "digest": "sha256:" + "d" * 64},
                ],
            }
        ]
        res_wfm = check_updates.compare_profile_release(wfm, mock_wfm_update)
        require(
            res_wfm["update_available"] is True
            and res_wfm["latest_tag"] == "v1.19"
            and res_wfm["latest_asset"] == "web-file-mgr-v1.19.elf",
            f"multi-ELF versioned update detection failed: {res_wfm}",
        )

        # Multi-payload combo update report labels entries as "<profile>/<payload>"
        # and compares .zip asset digests against asset_sha256.
        zip_combo = {
            "id": "demo-combo",
            "app_name": "Demo Combo",
            "payloads": [
                {"name": "base", "process_name": "base.elf"},
                {
                    "name": "ShadowMountPlus",
                    "process_name": "shadowmountplus.elf",
                    "repo": "drakmor/ShadowMountPlus",
                    "tag": "1.7beta13",
                    "asset": "ShadowMountPlus_1.7beta13.zip",
                    "archive_member": "shadowmountplus.elf",
                    "asset_sha256": "1" * 64,
                    "sha256": "2" * 64,
                },
            ],
        }
        mock_sm_rel = [
            {
                "tag_name": zip_combo["payloads"][1]["tag"],
                "draft": False,
                "html_url": "https://example.invalid/sm",
                "published_at": "2026-12-22T00:00:00Z",
                "assets": [
                    {
                        "name": zip_combo["payloads"][1]["asset"],
                        "digest": "sha256:" + zip_combo["payloads"][1]["asset_sha256"],
                    }
                ],
            }
        ]
        res_sm = check_updates.compare_profile_release(zip_combo, mock_sm_rel, payload=zip_combo["payloads"][1])
        require(
            res_sm["profile"] == "demo-combo/ShadowMountPlus" and res_sm["status"] == "up-to-date",
            f"unexpected combo update check result: {res_sm}",
        )

        mock_sm_next_zip = [
            {
                "tag_name": "1.7beta14",
                "draft": False,
                "html_url": "https://example.invalid/sm-14",
                "published_at": "2026-12-31T00:00:00Z",
                "assets": [
                    {"name": "ShadowMountPlus_1.7beta14.zip", "digest": "sha256:" + "e" * 64}
                ],
            }
        ]
        res_sm_zip = check_updates.compare_profile_release(zip_combo, mock_sm_next_zip, payload=zip_combo["payloads"][1])
        require(
            res_sm_zip["update_available"] is True and res_sm_zip["latest_asset"] == "ShadowMountPlus_1.7beta14.zip",
            f"zip-to-zip update detection failed: {res_sm_zip}",
        )

        mock_sm_bare_elf = [
            {
                "tag_name": "1.7beta15",
                "draft": False,
                "html_url": "https://example.invalid/sm-15",
                "published_at": "2026-12-31T00:00:00Z",
                "assets": [
                    {"name": "shadowmountplus.elf", "digest": "sha256:" + "f" * 64}
                ],
            }
        ]
        res_sm_elf = check_updates.compare_profile_release(zip_combo, mock_sm_bare_elf, payload=zip_combo["payloads"][1])
        require(
            res_sm_elf["update_available"] is True and res_sm_elf["latest_asset"] == "shadowmountplus.elf",
            f"zip-to-elf update detection failed: {res_sm_elf}",
        )

        # Stable profiles must skip GitHub prereleases by default unless include_prereleases=True
        mock_pre_and_stable = [
            {
                "tag_name": "v0.29-rc1",
                "draft": False,
                "prerelease": True,
                "html_url": "https://example.invalid/rc1",
                "published_at": "2026-12-31T00:00:00Z",
                "assets": [{"name": elfldr["payload"]["asset"], "digest": "sha256:" + "9" * 64}],
            },
            {
                "tag_name": elfldr["payload"]["tag"],
                "draft": False,
                "prerelease": False,
                "html_url": "https://example.invalid/stable",
                "published_at": "2026-12-16T00:00:00Z",
                "assets": [{"name": elfldr["payload"]["asset"], "digest": "sha256:" + elfldr["payload"]["sha256"]}],
            },
        ]
        res_skip_pre = check_updates.compare_profile_release(elfldr, mock_pre_and_stable)
        require(
            res_skip_pre["update_available"] is False and res_skip_pre["latest_tag"] == elfldr["payload"]["tag"],
            f"stable profile should skip prerelease by default: {res_skip_pre}",
        )
        res_inc_pre = check_updates.compare_profile_release(elfldr, mock_pre_and_stable, include_prereleases=True)
        require(
            res_inc_pre["update_available"] is True and res_inc_pre["latest_tag"] == "v0.29-rc1",
            f"include_prereleases=True should detect prerelease: {res_inc_pre}",
        )

        # Profiles with per-profile include_prereleases=true (e.g. pswloader) must still pick up
        # newer GitHub prereleases even when currently pinned to a stable release.
        psw_stable = json.loads(json.dumps(psw))
        psw_stable["payload"]["tag"] = "v1.4.22"
        psw_stable["payload"]["sha256"] = "1" * 64
        mock_psw_pre = [
            {
                "tag_name": "v1.4.4",
                "draft": False,
                "prerelease": True,
                "html_url": "https://example.invalid/psw-pre",
                "published_at": "2026-12-31T00:00:00Z",
                "assets": [{"name": "PSWloader.elf", "digest": "sha256:" + "a" * 64}],
            },
            {
                "tag_name": "v1.4.22",
                "draft": False,
                "prerelease": False,
                "html_url": "https://example.invalid/psw-stable",
                "published_at": "2026-12-26T00:00:00Z",
                "assets": [{"name": "PSWloader.elf", "digest": "sha256:" + "1" * 64}],
            },
        ]
        res_psw_pre = check_updates.compare_profile_release(psw_stable, mock_psw_pre)
        require(
            res_psw_pre["update_available"] is True and res_psw_pre["latest_tag"] == "v1.4.4",
            f"pswloader include_prereleases opt-in should detect prerelease: {res_psw_pre}",
        )

        # Profile pinned to a GitHub prerelease without a prerelease tag suffix (e.g. websrv v0.35)
        # must stay on v0.35 instead of downgrading to an older stable v0.34.
        mock_pinned_pre = [
            {
                "tag_name": websrv["payload"]["tag"],
                "draft": False,
                "prerelease": True,
                "html_url": "https://example.invalid/websrv-v0.35",
                "published_at": "2026-10-10T22:31:52Z",
                "assets": [{"name": websrv["payload"]["asset"], "digest": "sha256:" + websrv["payload"]["sha256"]}],
            },
            {
                "tag_name": "v0.34",
                "draft": False,
                "prerelease": False,
                "html_url": "https://example.invalid/websrv-v0.34",
                "published_at": "2026-08-02T19:51:42Z",
                "assets": [{"name": websrv["payload"]["asset"], "digest": "sha256:" + "8" * 64}],
            },
        ]
        res_pinned_pre = check_updates.compare_profile_release(websrv, mock_pinned_pre)
        require(
            res_pinned_pre["update_available"] is False
            and res_pinned_pre["latest_tag"] == websrv["payload"]["tag"]
            and res_pinned_pre["status"] == "up-to-date",
            f"pinned prerelease must not downgrade to older stable: {res_pinned_pre}",
        )

        # No-downgrade guard: if a newer release omits the expected asset, never pick a release
        # older than the currently pinned tag.
        mock_no_downgrade = [
            {
                "tag_name": "v9.99",
                "draft": False,
                "prerelease": False,
                "html_url": "https://example.invalid/v9.99",
                "published_at": "2026-12-31T00:00:00Z",
                "assets": [{"name": "README.txt"}],
            },
            {
                "tag_name": elfldr["payload"]["tag"],
                "draft": False,
                "prerelease": False,
                "html_url": "https://example.invalid/current",
                "published_at": "2026-11-19T00:00:00Z",
                "assets": [{"name": elfldr["payload"]["asset"], "digest": "sha256:" + elfldr["payload"]["sha256"]}],
            },
            {
                "tag_name": "v0.27",
                "draft": False,
                "prerelease": False,
                "html_url": "https://example.invalid/old",
                "published_at": "2026-10-01T00:00:00Z",
                "assets": [{"name": elfldr["payload"]["asset"], "digest": "sha256:" + "7" * 64}],
            },
        ]
        res_no_down = check_updates.compare_profile_release(elfldr, mock_no_downgrade)
        require(
            res_no_down["update_available"] is False
            and res_no_down["latest_tag"] == elfldr["payload"]["tag"],
            f"must never downgrade to older release: {res_no_down}",
        )

        # apply_updates ELF validation, zip extraction, profile JSON & README patching
        valid_elf = bytearray(128)
        valid_elf[0:4] = b"\x7fELF"
        valid_elf[4] = 2  # ELFCLASS64
        valid_elf[5] = 1  # ELFDATA2LSB
        valid_elf[18:20] = (62).to_bytes(2, "little")  # EM_X86_64
        valid_elf_bytes = bytes(valid_elf)
        valid_elf_sha = apply_updates.sha256_bytes(valid_elf_bytes)

        insp = apply_updates.inspect_downloaded_asset(
            valid_elf_bytes, "demo.elf", expected_digest=valid_elf_sha
        )
        require(insp["sha256"] == valid_elf_sha and insp["is_zip"] is False, f"unexpected inspect: {insp}")

        bad_elf_rejected = False
        try:
            apply_updates.inspect_downloaded_asset(b"NOT-AN-ELF" * 20, "bad.elf")
        except ValueError:
            bad_elf_rejected = True
        require(bad_elf_rejected, "non-ELF payload must be rejected by apply_updates")

        digest_mismatch_rejected = False
        try:
            apply_updates.inspect_downloaded_asset(valid_elf_bytes, "demo.elf", expected_digest="0" * 64)
        except ValueError:
            digest_mismatch_rejected = True
        require(digest_mismatch_rejected, "SHA-256 digest mismatch must be rejected by apply_updates")

        with tempfile.TemporaryDirectory() as upd_tmp:
            prof_copy = os.path.join(upd_tmp, "elfldr.json")
            with open(os.path.join(ROOT, "profiles", "elfldr.json"), "r", encoding="utf-8") as src_f:
                orig_elfldr_json = src_f.read()
            with open(prof_copy, "w", encoding="utf-8") as dst_f:
                dst_f.write(orig_elfldr_json)

            apply_updates.apply_payload_update_to_json(
                prof_copy, "elfldr", "v0.29", "elfldr-ps5.elf", insp
            )
            with open(prof_copy, "r", encoding="utf-8") as f:
                patched_prof = json.load(f)
            require(
                patched_prof["payload"]["tag"] == "v0.29"
                and patched_prof["payload"]["sha256"] == valid_elf_sha,
                f"profile JSON patch failed: {patched_prof}",
            )

            readme_copy = os.path.join(upd_tmp, "README.md")
            with open(readme_copy, "w", encoding="utf-8") as rf:
                rf.write(
                    '<sub>by <a href="https://github.com/ps5-payload-dev/elfldr">John Törnblom</a> &middot; <code>v0.28</code></sub>\n'
                )
            changed_readme = apply_updates.update_readme_version(
                readme_copy, "ps5-payload-dev/elfldr", "v0.28", "v0.29"
            )
            require(changed_readme is True, "README version update failed")
            with open(readme_copy, "r", encoding="utf-8") as rf:
                require("<code>v0.29</code>" in rf.read(), "README version tag not updated")

            pr_md = apply_updates.format_pr_summary(
                [{
                    "profile": "elfldr",
                    "app_name": "ELF Loader",
                    "repo": "ps5-payload-dev/elfldr",
                    "old_tag": "v0.28",
                    "new_tag": "v0.29",
                    "sha256": valid_elf_sha,
                    "release_url": "https://github.com/ps5-payload-dev/elfldr/releases/tag/v0.29",
                }],
                [],
                15,
            )
            require("ELF Loader" in pr_md and "v0.29" in pr_md and "catalog.yml" in pr_md, "unexpected PR summary")

            # homebrew_zip validation, update detection & JSON patching
            import io
            import zipfile
            pkg_buf = io.BytesIO()
            with zipfile.ZipFile(pkg_buf, "w", compression=zipfile.ZIP_DEFLATED) as zf:
                zf.writestr("PPSA99000/eboot.bin", b"\x7fELFprospero-test")
                zf.writestr("PPSA99000/sce_sys/param.json", json.dumps({"titleId": "PPSA99000", "titleName": "ProsperoStore"}))
            pkg_bytes = pkg_buf.getvalue()
            pkg_sha = apply_updates.sha256_bytes(pkg_bytes)

            pkg_insp = apply_updates.inspect_downloaded_homebrew_zip(
                pkg_bytes, "PPSA99000.zip", title_id="PPSA99000", zip_root="PPSA99000", expected_digest=pkg_sha
            )
            require(pkg_insp["sha256"] == pkg_sha and pkg_insp["size"] == len(pkg_bytes), f"unexpected pkg inspect: {pkg_insp}")

            bad_pkg_tid = False
            try:
                apply_updates.inspect_downloaded_homebrew_zip(
                    pkg_bytes, "PPSA99000.zip", title_id="PPSA99999", zip_root="PPSA99000"
                )
            except ValueError:
                bad_pkg_tid = True
            require(bad_pkg_tid, "homebrew_zip titleId mismatch must be rejected")

            # Excessive nesting (>16 segments) in homebrew_zip must be rejected for parity with store/zip_extract.c
            deep_buf = io.BytesIO()
            with zipfile.ZipFile(deep_buf, "w", compression=zipfile.ZIP_STORED) as zf:
                zf.writestr("PPSA99000/eboot.bin", b"\x7fELFprospero-test")
                zf.writestr("PPSA99000/sce_sys/param.json", json.dumps({"titleId": "PPSA99000"}))
                zf.writestr("PPSA99000/" + "/".join(f"d{i}" for i in range(17)) + "/x.bin", b"x")
            deep_rejected = False
            try:
                apply_updates.inspect_downloaded_homebrew_zip(
                    deep_buf.getvalue(), "PPSA99000.zip", title_id="PPSA99000", zip_root="PPSA99000"
                )
            except ValueError:
                deep_rejected = True
            require(deep_rejected, "homebrew_zip with >16 nesting depth must be rejected")

            pkg_prof_copy = os.path.join(upd_tmp, "prosperostore.json")
            shutil.copy2(os.path.join(ROOT, "profiles", "prosperostore.json"), pkg_prof_copy)
            apply_updates.apply_package_update_to_json(pkg_prof_copy, "v1.000.125", "PPSA99000.zip", pkg_insp)
            with open(pkg_prof_copy, "r", encoding="utf-8") as pf:
                patched_pkg = json.load(pf)
            require(
                patched_pkg["package"]["tag"] == "v1.000.125"
                and patched_pkg["package"]["sha256"] == pkg_sha
                and patched_pkg["package"]["size"] == len(pkg_bytes),
                f"homebrew_zip JSON patch failed: {patched_pkg}",
            )

            # Negative homebrew_zip profile validation (bad install_dir & NPXS title_id)
            bad_hb_dir = os.path.join(upd_tmp, "bad_hb_dir.json")
            bad_hb = json.loads(json.dumps(patched_pkg))
            bad_hb["package"]["install_dir"] = "/user/app/PPSA99000"
            with open(bad_hb_dir, "w", encoding="utf-8") as bf:
                json.dump(bad_hb, bf)
            expect_profile_error(lambda: profile_config.load_profile(bad_hb_dir, env={}), "bad homebrew_zip install_dir")

            bad_hb_npxs = os.path.join(upd_tmp, "bad_hb_npxs.json")
            bad_hb2 = json.loads(json.dumps(patched_pkg))
            bad_hb2["title_id"] = "NPXS40002"
            bad_hb2["package"]["install_dir"] = "/data/homebrew/NPXS40002"
            with open(bad_hb_npxs, "w", encoding="utf-8") as bf:
                json.dump(bad_hb2, bf)
            expect_profile_error(lambda: profile_config.load_profile(bad_hb_npxs, env={}), "homebrew_zip system title_id")

        # Independent sequential versioning (v1, v2, v3, ... ignoring upstream semver and catalog tags)
        upstream_only = ["v0.8.4", "v0.9.0", "v0.9.1-17064f8", "v0.9.1-pre-8736bec", "v1-pre-abc1234", "vpswloader-2", "catalog"]
        require(gen_version.parse_sequential_tags(upstream_only) == [], "upstream/non-integer/catalog tags must be ignored")
        require(gen_version.resolve_base_version(all_tags=upstream_only, head_tags=[], dirty=False) == "1", "first fork version must be 1")

        # Numeric sorting: v10 > v9 -> next is 11
        seq_tags = upstream_only + ["v1", "v2", "v9", "v10"]
        require(gen_version.parse_sequential_tags(seq_tags) == [1, 2, 9, 10], "numeric tag parsing failed")
        require(gen_version.resolve_base_version(all_tags=seq_tags, head_tags=[], dirty=False) == "11", "next version after v10 must be 11")

        # Clean checkout already tagged v10 reproduces v10; dirty checkout advances to 11
        require(gen_version.resolve_base_version(all_tags=seq_tags, head_tags=["v10"], dirty=False) == "10", "clean tagged HEAD must keep its v<N>")
        require(gen_version.resolve_base_version(all_tags=seq_tags, head_tags=["v10"], dirty=True) == "11", "dirty tagged HEAD must advance to next N")

        stable_clean = gen_version.get_version_info(
            build_type="stable", env={}, all_tags=["v1", "v2"], head_tags=[], git_hash="abc1234", dirty=False
        )
        require(stable_clean["base"] == "3" and stable_clean["full"] == "3", f"unexpected stable version: {stable_clean}")

        stable_dirty = gen_version.get_version_info(
            build_type="stable", env={}, all_tags=["v1", "v2"], head_tags=[], git_hash="abc1234", dirty=True
        )
        require(stable_dirty["full"].startswith("3-dirty-"), f"unexpected dirty stable version: {stable_dirty}")

        dev_clean = gen_version.get_version_info(
            build_type="dev", env={}, all_tags=["v1", "v2"], head_tags=[], git_hash="abc1234", dirty=False
        )
        require(dev_clean["full"] == "3-dev-abc1234", f"unexpected dev version: {dev_clean}")

        pre_clean = gen_version.get_version_info(
            build_type="pre-release", env={}, all_tags=["v1", "v2"], head_tags=[], git_hash="abc1234", dirty=False
        )
        require(pre_clean["full"] == "3-pre-abc1234", f"unexpected pre-release version: {pre_clean}")

        custom_ver = gen_version.get_version_info(
            build_type="stable", env={"CUSTOM_VERSION": "cache-test"}, all_tags=["v1"], head_tags=[], git_hash="abc1234", dirty=False
        )
        require(custom_ver["full"] == "2-cache-test", f"unexpected custom version: {custom_ver}")

        # Unsafe CUSTOM_VERSION / BUILD_VERSION must be rejected, and header_text must still escape safely
        bad_custom = False
        try:
            gen_version.get_version_info(
                build_type="stable", env={"CUSTOM_VERSION": 'q"b\\n\n'}, all_tags=["v1"], head_tags=[], git_hash="abc1234", dirty=False
            )
        except ValueError:
            bad_custom = True
        require(bad_custom, "unsafe CUSTOM_VERSION must raise ValueError")
        vh = gen_version.header_text({
            "base": "2",
            "build_type": "stable",
            "suffix": "abc1234",
            "full": '2-q"b\\n\n',
            "build_time": "2026-01-01 00:00:00 UTC",
        })
        require(r'#define WKAL_FULL_VERSION "2-q\"b\\n"' in vh, f"unexpected escaped version header:\n{vh}")

        # Non-hex sha256 digest in GitHub API response must be ignored safely
        require(check_updates._extract_sha256({"digest": "sha256:" + "z" * 64}) == "", "non-hex digest must be rejected")
        require(check_updates._extract_sha256({"digest": "sha256:" + "A" * 64}) == "a" * 64, "valid hex digest failed")

        # HTTP downgrade redirect in apply_updates and check_updates must be refused
        for mod_name, handler in (
            ("apply_updates", apply_updates._HttpsOnlyRedirectHandler()),
            ("check_updates", check_updates._HttpsOnlyRedirectHandler()),
        ):
            redir_blocked = False
            try:
                handler.redirect_request(
                    None, None, 302, "Found", {}, "http://evil.example/payload.elf"
                )
            except ValueError:
                redir_blocked = True
            require(redir_blocked, f"non-HTTPS redirect must be rejected by {mod_name}")

    print("Profile checks passed: validation, PNG icons, update checker, upstream isolation, custom shortcut staging and collision guards.")


if __name__ == "__main__":
    main()

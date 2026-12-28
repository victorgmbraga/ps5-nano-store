#!/usr/bin/env python3
"""Tests for tools/gen_release_manifest.py, tools/catalog_plan.py, and tools/gen_store_assets.py."""

import copy
import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

from catalog_plan import plan_catalog_update, plan_store_release, render_catalog_notes
from gen_release_manifest import build_icons_catalog, build_manifest, main as manifest_main
from gen_store_assets import ICON_MAP, build_inlined_html, main as assets_main
from profile_config import validate_all_profiles


def require(cond, msg):
    if not cond:
        raise AssertionError(msg)


def test_release_manifest():
    profiles = validate_all_profiles()
    shortcut_profiles = [p for p in profiles if p.get("kind", "shortcut") == "shortcut"]
    package_profiles = [p for p in profiles if p.get("kind") == "homebrew_zip"]
    with tempfile.TemporaryDirectory() as tmp:
        assets_dir = os.path.join(tmp, "release-assets")
        os.makedirs(assets_dir)

        expected_hashes = {}
        for idx, p in enumerate(shortcut_profiles):
            elf_name = f"{p['elf_prefix']}_v42.elf"
            data = f"DUMMY-ELF-{p['id']}-{idx}".encode("utf-8") * 16
            path = os.path.join(assets_dir, elf_name)
            with open(path, "wb") as f:
                f.write(data)
            expected_hashes[p["id"]] = (elf_name, len(data), hashlib.sha256(data).hexdigest())

        store_data = b"DUMMY-STORE-ELF" * 32
        store_name = "nano-store_v42.elf"
        with open(os.path.join(assets_dir, store_name), "wb") as f:
            f.write(store_data)

        out_path = os.path.join(assets_dir, "manifest.json")
        rc = manifest_main([
            "--assets-dir", assets_dir,
            "--version", "42",
            "--tag", "v42",
            "--repo", "victorgmbraga/ps5-nano-store",
            "--output", out_path,
        ])
        require(rc == 0, "manifest_main returned non-zero")
        require(os.path.isfile(out_path), "manifest.json was not written")

        with open(out_path, "r", encoding="utf-8") as f:
            manifest = json.load(f)

        require(manifest["schema"] == 1, "unexpected schema version")
        require(manifest["version"] == "42", "unexpected version")
        require(manifest["tag"] == "v42", "unexpected tag")
        require(manifest["repo"] == "victorgmbraga/ps5-nano-store", "unexpected repo")
        require(len(manifest["profiles"]) == len(shortcut_profiles), "profile count mismatch")
        require(len(manifest.get("packages") or []) == len(package_profiles), "package count mismatch")

        pkg_by_id = {entry["id"]: entry for entry in (manifest.get("packages") or [])}
        require("prosperostore" in pkg_by_id, "prosperostore missing from manifest packages")
        ps_entry = pkg_by_id["prosperostore"]
        require(ps_entry["kind"] == "homebrew_zip", "prosperostore kind mismatch")
        require(ps_entry["title_id"] == "PPSA99000", "prosperostore title_id mismatch")
        require(ps_entry["author"] == "darkxex", "prosperostore author mismatch")
        require(ps_entry["install_dir"] == "/data/homebrew/PPSA99000", "prosperostore install_dir mismatch")
        require(
            ps_entry["url"].startswith("https://github.com/darkxex/ProsperoStore/releases/download/"),
            f"unexpected prosperostore url: {ps_entry['url']}",
        )

        # nano-store must appear first; WKKS00001 variants live in ps5-nano-jb.
        require(manifest["profiles"][0]["id"] == "nano-store", "nano-store must be first")
        require(all(e["title_id"] != "WKKS00001" for e in manifest["profiles"]),
                "ps5-nano-store manifest must not duplicate ps5-nano-jb WKKS00001 variants")

        by_id = {entry["id"]: entry for entry in manifest["profiles"]}
        for pid, (elf_name, size, sha) in expected_hashes.items():
            entry = by_id[pid]
            require(entry["elf"] == elf_name, f"elf name mismatch for {pid}")
            require(entry["size"] == size, f"size mismatch for {pid}")
            require(entry["sha256"] == sha, f"sha256 mismatch for {pid}")
            require(
                entry["url"] == f"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v42/{elf_name}",
                f"unexpected url for {pid}: {entry['url']}",
            )
            require(bool(entry["summary"]), f"missing summary for {pid}")
            require(bool(entry.get("author")), f"missing author for {pid}")

        require(by_id["ftpsrv"]["placement"] == "media", "ftpsrv placement must be media")
        require(by_id["ftpsrv"]["author"] == "John Törnblom", f"unexpected ftpsrv author: {by_id['ftpsrv']['author']}")
        require(by_id["pswloader"]["author"] == "mr-Native", f"unexpected pswloader author: {by_id['pswloader']['author']}")
        require(by_id["pkg-manager"]["author"] == "itsPLK", f"unexpected pkg-manager author: {by_id['pkg-manager']['author']}")
        require(by_id["ps5upload"]["author"] == "PhantomPtr", f"unexpected ps5upload author: {by_id['ps5upload']['author']}")
        require(by_id["nexovr"]["author"] == "LPZ", f"unexpected nexovr author: {by_id['nexovr']['author']}")
        require(by_id["nano-store"]["author"] == "victorgmbraga", f"unexpected nano-store author: {by_id['nano-store']['author']}")
        require(by_id["nano-store"]["title_id"] == "WKMG00001", "nano-store title_id mismatch")
        require("v42" in by_id["nano-store"]["summary"], f"unexpected nano-store summary: {by_id['nano-store']['summary']}")

        store = manifest.get("store")
        require(store is not None, "store entry missing")
        require(store["elf"] == store_name, "store elf mismatch")
        require(store["size"] == len(store_data), "store size mismatch")
        require(store["sha256"] == hashlib.sha256(store_data).hexdigest(), "store sha256 mismatch")

        # Empty directory must fail loudly.
        empty_dir = os.path.join(tmp, "empty")
        os.makedirs(empty_dir)
        failed = False
        try:
            build_manifest(empty_dir, "42", "v42", "victorgmbraga/ps5-nano-store")
        except SystemExit:
            failed = True
        require(failed, "build_manifest must fail when no ELFs match")


def test_decoupled_catalog_merge_and_icons():
    profiles = validate_all_profiles()
    shortcut_profiles = [p for p in profiles if p.get("kind", "shortcut") == "shortcut"]
    repo = "victorgmbraga/ps5-nano-store"

    with tempfile.TemporaryDirectory() as tmp:
        # 1. Full Store v3 + rolling `catalog` bootstrap
        boot_dir = os.path.join(tmp, "boot")
        os.makedirs(boot_dir)
        for p in shortcut_profiles:
            ver = "3" if p["id"] == "nano-store" else p["app_version"]
            elf_name = f"{p['elf_prefix']}_v{ver}.elf"
            with open(os.path.join(boot_dir, elf_name), "wb") as f:
                f.write(f"BOOT-{p['id']}-{ver}".encode("utf-8") * 12)
        with open(os.path.join(boot_dir, "nano-store_v3.elf"), "wb") as f:
            f.write(b"BOOT-STORE-V3" * 20)

        boot_manifest_path = os.path.join(tmp, "boot_manifest.json")
        icons_path = os.path.join(tmp, "icons.json")
        obsolete_path = os.path.join(tmp, "boot_obsolete.txt")
        rc = manifest_main([
            "--assets-dir", boot_dir,
            "--version", "3",
            "--tag", "v3",
            "--repo", repo,
            "--catalog-tag", "catalog",
            "--store-version", "3",
            "--store-tag", "v3",
            "--output", boot_manifest_path,
            "--icons-output", icons_path,
            "--obsolete-out", obsolete_path,
        ])
        require(rc == 0, "decoupled bootstrap manifest_main failed")

        with open(boot_manifest_path, "r", encoding="utf-8") as f:
            boot_m = json.load(f)
        by_id = {e["id"]: e for e in boot_m["profiles"]}
        elfldr_ver = next(p["app_version"] for p in profiles if p["id"] == "elfldr")
        elfldr_next = f"{elfldr_ver}.1"
        require(by_id["nano-store"]["version"] == "3", "nano-store version mismatch")
        require(by_id["nano-store"]["tag"] == "v3", "nano-store tag mismatch")
        require(
            by_id["nano-store"]["url"] == f"https://github.com/{repo}/releases/download/v3/nano-store-shortcut_v3.elf",
            f"unexpected nano-store url: {by_id['nano-store']['url']}",
        )
        require(by_id["elfldr"]["version"] == elfldr_ver, "elfldr per-app version mismatch")
        require(by_id["elfldr"]["tag"] == f"v{elfldr_ver}", "elfldr per-app tag mismatch")
        require(
            by_id["elfldr"]["url"] == f"https://github.com/{repo}/releases/download/catalog/nano-store-elfldr_v{elfldr_ver}.elf",
            f"unexpected elfldr catalog url: {by_id['elfldr']['url']}",
        )
        require(boot_m["store"]["version"] == "3" and boot_m["store"]["tag"] == "v3", "store block mismatch")
        with open(obsolete_path, "r", encoding="utf-8") as f:
            require(f.read().strip() == "", "bootstrap must not report obsolete ELFs")

        # Dynamic icons.json validation
        with open(icons_path, "r", encoding="utf-8") as f:
            icons_doc = json.load(f)
        require(icons_doc["schema"] == 1, "icons.json schema mismatch")
        for expected_key in (
            "icon", "nano-jb", "nano-store", "elfldr", "ftpsrv", "pswloader", "ps5-linux",
            "pkg-manager", "garlic-savemgr", "prefbar", "cheatrunner",
            "ps5-app-dumper", "ps4mount", "disk-space-analyzer", "date-time-sync",
            "ps5upload", "nexovr", "prosperostore",
        ):
            require(
                expected_key in icons_doc["icons"] and icons_doc["icons"][expected_key].startswith("<svg"),
                f"missing SVG in icons.json for {expected_key}",
            )

        # 2. Incremental single-app update: bump elfldr in catalog
        inc_dir = os.path.join(tmp, "inc")
        os.makedirs(inc_dir)
        new_elfldr_data = f"NEW-ELFLDR-{elfldr_next}".encode("utf-8") * 30
        with open(os.path.join(inc_dir, f"nano-store-elfldr_v{elfldr_next}.elf"), "wb") as f:
            f.write(new_elfldr_data)

        updated_profiles = copy.deepcopy(profiles)
        for p in updated_profiles:
            if p["id"] == "elfldr":
                p["app_version"] = elfldr_next
                p["payload"]["tag"] = f"v{elfldr_next}"
                p["payloads"][0]["tag"] = f"v{elfldr_next}"

        inc_obs = os.path.join(tmp, "inc_obsolete.txt")
        inc_m = build_manifest(
            assets_dir=inc_dir,
            version="catalog",
            tag="catalog",
            repo=repo,
            profiles=updated_profiles,
            existing_manifest=boot_m,
            catalog_tag="catalog",
            obsolete_out=inc_obs,
        )
        inc_by_id = {e["id"]: e for e in inc_m["profiles"]}
        require(inc_by_id["elfldr"]["version"] == elfldr_next, "elfldr version was not updated")
        require(inc_by_id["elfldr"]["elf"] == f"nano-store-elfldr_v{elfldr_next}.elf", "elfldr filename mismatch")
        require(
            inc_by_id["elfldr"]["sha256"] == hashlib.sha256(new_elfldr_data).hexdigest(),
            "elfldr sha256 mismatch",
        )
        # Untouched apps and nano-store must be preserved verbatim
        require(inc_by_id["nano-store"] == by_id["nano-store"], "nano-store entry was unexpectedly mutated")
        require(inc_by_id["ftpsrv"] == by_id["ftpsrv"], "untouched ftpsrv entry was unexpectedly mutated")
        require(inc_m["store"] == boot_m["store"], "store block was not preserved during catalog merge")
        with open(inc_obs, "r", encoding="utf-8") as f:
            obs_lines = [l.strip() for l in f if l.strip()]
        require(obs_lines == [f"nano-store-elfldr_v{elfldr_ver}.elf"], f"unexpected obsolete list: {obs_lines}")

        # 3. Removed catalog profile cleanup
        prev_with_ghost = copy.deepcopy(boot_m)
        prev_with_ghost["profiles"].append({
            "id": "retired-tool",
            "app_name": "Retired Tool",
            "title_id": "WKRT00001",
            "port": 18195,
            "thread_name": "wkrt.elf",
            "placement": "media",
            "hide_after_launch": False,
            "summary": "retired v1.0",
            "version": "1.0",
            "tag": "v1.0",
            "repo": repo,
            "elf": "nano-store-retired-tool_v1.0.elf",
            "sha256": "a" * 64,
            "size": 1000,
            "url": f"https://github.com/{repo}/releases/download/catalog/nano-store-retired-tool_v1.0.elf",
        })
        rem_obs = os.path.join(tmp, "rem_obsolete.txt")
        rem_m = build_manifest(
            assets_dir=os.path.join(tmp, "empty_inc"),
            version="catalog",
            tag="catalog",
            repo=repo,
            profiles=profiles,
            existing_manifest=prev_with_ghost,
            catalog_tag="catalog",
            obsolete_out=rem_obs,
        )
        require("retired-tool" not in {e["id"] for e in rem_m["profiles"]}, "removed profile lingered in manifest")
        with open(rem_obs, "r", encoding="utf-8") as f:
            rem_lines = [l.strip() for l in f if l.strip()]
        require(rem_lines == ["nano-store-retired-tool_v1.0.elf"], f"removed profile ELF missing from obsolete: {rem_lines}")


def test_catalog_plan():
    profiles = validate_all_profiles()
    repo = "victorgmbraga/ps5-nano-store"
    util_ids = sorted(p["id"] for p in profiles if p.get("kind", "shortcut") == "shortcut" and p["id"] != "nano-store")
    pkg_profiles = [p for p in profiles if p.get("kind") == "homebrew_zip"]

    # Build a synthetic up-to-date catalog manifest
    existing = {
        "schema": 1,
        "version": "3",
        "tag": "v3",
        "repo": repo,
        "generated_at": "2026-12-23T12:00:00Z",
        "profiles": [],
        "packages": [],
    }
    for p in profiles:
        if p.get("kind") == "homebrew_zip":
            pkg = p["package"]
            existing["packages"].append({
                "id": p["id"],
                "kind": "homebrew_zip",
                "app_name": p["app_name"],
                "author": p["author"],
                "title_id": p["title_id"],
                "version": p["app_version"],
                "tag": pkg["tag"],
                "repo": pkg["repo"],
                "asset": pkg["asset"],
                "sha256": pkg["sha256"],
                "size": pkg["size"],
                "url": pkg["url"],
            })
            continue
        is_store = p["id"] == "nano-store"
        ver = "3" if is_store else p["app_version"]
        rel_tag = "v3" if is_store else "catalog"
        existing["profiles"].append({
            "id": p["id"],
            "app_name": p["app_name"],
            "title_id": p["title_id"],
            "version": ver,
            "tag": f"v{ver}",
            "elf": f"{p['elf_prefix']}_v{ver}.elf",
            "url": f"https://github.com/{repo}/releases/download/{rel_tag}/{p['elf_prefix']}_v{ver}.elf",
        })

    # Bootstrap when no existing manifest
    p_boot = plan_catalog_update(mode="changed", changed_files=[], existing_manifest=None, profiles=profiles)
    require(p_boot["profiles"] == util_ids and p_boot["needs_publish"] is True, f"bad bootstrap plan: {p_boot}")
    require(p_boot["packages"] == sorted(p["id"] for p in pkg_profiles), f"bad bootstrap packages: {p_boot}")

    # Changing a homebrew_zip profile publishes catalog metadata with 0 ELF rebuilds
    p_pkg = plan_catalog_update(
        mode="changed",
        changed_files=["profiles/prosperostore.json"],
        existing_manifest=existing,
        profiles=profiles,
    )
    require(
        p_pkg["profiles"] == [] and p_pkg["packages"] == ["prosperostore"] and p_pkg["needs_publish"] is True,
        f"bad package-only plan: {p_pkg}",
    )

    # Single changed profile JSON
    p_one = plan_catalog_update(
        mode="changed",
        changed_files=["profiles/elfldr.json"],
        existing_manifest=existing,
        profiles=profiles,
    )
    require(p_one["profiles"] == ["elfldr"] and p_one["needs_publish"] is True, f"bad single plan: {p_one}")

    # Single changed utility SVG icon rebuilds only that profile
    p_icon = plan_catalog_update(
        mode="changed",
        changed_files=["assets/ftpsrv-icon.svg"],
        existing_manifest=existing,
        profiles=profiles,
    )
    require(p_icon["profiles"] == ["ftpsrv"] and p_icon["needs_publish"] is True, f"bad icon plan: {p_icon}")

    # External SVG icon change (kstuff-ng-icon.svg) publishes icons.json with 0 ELF rebuilds
    p_ext_svg = plan_catalog_update(
        mode="changed",
        changed_files=["assets/kstuff-ng-icon.svg"],
        existing_manifest=existing,
        profiles=profiles,
    )
    require(p_ext_svg["profiles"] == [] and p_ext_svg["needs_publish"] is True, f"bad ext svg plan: {p_ext_svg}")

    # Unrelated doc edit requires no catalog publish
    p_noop = plan_catalog_update(
        mode="changed",
        changed_files=["README.md"],
        existing_manifest=existing,
        profiles=profiles,
    )
    require(p_noop["profiles"] == [] and p_noop["needs_publish"] is False, f"bad noop plan: {p_noop}")

    # Legacy v2 URL in existing manifest triggers migration build
    legacy_existing = copy.deepcopy(existing)
    for item in legacy_existing["profiles"]:
        if item["id"] == "ps5save":
            item["url"] = f"https://github.com/{repo}/releases/download/v2/nano-store-ps5save_v2.elf"
    p_mig = plan_catalog_update(
        mode="changed",
        changed_files=[],
        existing_manifest=legacy_existing,
        profiles=profiles,
    )
    require(p_mig["profiles"] == ["ps5save"], f"legacy URL migration failed: {p_mig}")

    # Store-only release plan rebuilds ZERO utility apps
    r_store = plan_store_release(
        changed_files=["frontend/store/index.html", "store/http_server.c"],
        existing_manifest=existing,
        rebuild_catalog="auto",
        profiles=profiles,
    )
    require(r_store["catalog_profiles"] == [] and r_store["reason"] == "store-only", f"bad store-only plan: {r_store}")

    # Engine change rebuilds ALL utility apps (including SDK dependency updates)
    r_engine = plan_store_release(
        changed_files=["src/main.c"],
        existing_manifest=existing,
        rebuild_catalog="auto",
        profiles=profiles,
    )
    require(r_engine["catalog_profiles"] == util_ids and r_engine["engine_changed"] is True, f"bad engine plan: {r_engine}")

    r_sdk_deps = plan_store_release(
        changed_files=["tools/build_sdk_deps.sh"],
        existing_manifest=existing,
        rebuild_catalog="auto",
        profiles=profiles,
    )
    require(r_sdk_deps["catalog_profiles"] == util_ids and r_sdk_deps["engine_changed"] is True, f"bad build_sdk_deps plan: {r_sdk_deps}")

    # Catalog release notes rendering
    elfldr_ver = next(p["app_version"] for p in profiles if p["id"] == "elfldr")
    notes = render_catalog_notes(existing, repo=repo, catalog_tag="catalog", sha="abc1234")
    require("manifest.json" in notes and "icons.json" in notes, "catalog notes missing metadata links")
    require(f"| `elfldr` | ELF Loader | `v{elfldr_ver}` |" in notes, "catalog notes missing elfldr row")
    require("Native PS5 Homebrew Packages" in notes and "| `prosperostore` | ProsperoStore |" in notes, "catalog notes missing prosperostore package row")
    require("PSWloader Notice" in notes, "catalog notes missing PSWloader notice")


def test_store_assets_and_ui_js():
    html_in = os.path.join(ROOT, "frontend", "store", "index.html")
    html_bytes = build_inlined_html(html_in)
    html_text = html_bytes.decode("utf-8")

    require("/*[[ICONS_JSON]]*/" not in html_text, "ICONS_JSON placeholder was not replaced")
    for icon_id in ICON_MAP:
        require(f'"{icon_id}":"<svg' in html_text, f"missing inlined SVG for {icon_id}")
    require("X-WKALI-Request" in html_text, "Store UI must send X-WKALI-Request header")
    require(
        'id="appsGrid"' in html_text
        and 'id="variantsSection"' not in html_text
        and 'id="variantsGrid"' not in html_text,
        "Store UI must render Nano JB and other apps in a single unified grid without category sections",
    )
    require(
        "job.stage === 'reloading'" in html_text,
        "Store UI must handle in-place HomeUI reload status",
    )
    require(
        "card-author" in html_text and "DEFAULT_AUTHORS" in html_text,
        "Store UI must render developer credits on app cards",
    )
    require(
        "max-width: none;" in html_text
        and "minmax(345px, 1fr)" in html_text
        and "sortProfilesForDisplay" in html_text,
        "Store UI must use full-width layout with larger tiles (1 fewer column) and sort installed apps first",
    )
    require(
        'class="actionbar"' not in html_text
        and 'id="btnTopUpdate"' not in html_text
        and 'id="btnInstallSel"' in html_text
        and 'id="btnUpdateAll"' in html_text
        and 'id="btnReinstall"' in html_text
        and 'id="btnRefresh"' in html_text
        and 'id="btnExit"' in html_text,
        "Store UI must place all action buttons in the top bar with no bottom actionbar",
    )
    require(
        "/api/install" in html_text
        and "/api/update-all" in html_text
        and "/api/icons" in html_text
        and "/api/uninstall" not in html_text
        and "data-uninstall" not in html_text,
        "Store UI must expose install/update/icons routes without uninstall",
    )

    # Syntax-check the inline <script> block and verify sortProfilesForDisplay behavior with Node.js.
    m = re.search(r"<script>([\s\S]*?)</script>", html_text)
    require(m is not None, "missing <script> tag in Store index.html")
    with tempfile.TemporaryDirectory() as tmp:
        js_path = os.path.join(tmp, "store_ui.js")
        with open(js_path, "w", encoding="utf-8") as f:
            f.write(m.group(1))
        proc = subprocess.run(["node", "--check", js_path], capture_output=True, text=True)
        require(proc.returncode == 0, f"Store UI JS syntax error:\n{proc.stderr}")

        sort_m = re.search(r"(function sortProfilesForDisplay\([\s\S]*?\n    \})", m.group(1))
        require(sort_m is not None, "missing sortProfilesForDisplay function in Store UI")
        sort_test_js = (
            sort_m.group(1)
            + "\nconst out = sortProfilesForDisplay(["
              "{id:'a',installed:false},{id:'b',installed:true},{id:'c',installed:false},{id:'d',installed:true}"
              "]).map(x => x.id).join(',');"
              "if (out !== 'b,d,a,c') { throw new Error('bad order: ' + out); }\n"
        )
        sort_proc = subprocess.run(["node", "-e", sort_test_js], capture_output=True, text=True)
        require(sort_proc.returncode == 0, f"sortProfilesForDisplay test failed:\n{sort_proc.stderr}")

        # Behavioral headless DOM test for Store UI script:
        # verifies focus-preserving setHtmlIfChanged, card selection, dynamic icon XSS guard,
        # transient HTTP 500 resilience, and /api/exit 409 handling.
        ui_test_js = r"""
const assert = require('node:assert/strict');
const fs = require('node:fs');
const vm = require('node:vm');

const scriptSrc = fs.readFileSync(process.argv[1], 'utf8');

function makeClassList() {
  const set = new Set();
  return {
    add: (c) => set.add(c),
    remove: (c) => set.delete(c),
    contains: (c) => set.has(c),
  };
}

function makeEl(id) {
  let _html = '';
  let htmlWrites = 0;
  const el = {
    id,
    className: '',
    textContent: '',
    disabled: false,
    src: '',
    classList: makeClassList(),
    attrs: {},
    getAttribute(k) { return k === 'src' ? this.src : (this.attrs[k] || null); },
    get innerHTML() { return _html; },
    set innerHTML(v) { _html = String(v); htmlWrites++; },
    get htmlWrites() { return htmlWrites; },
    querySelectorAll() {
      const ids = [];
      const re = /data-profile="([^"]+)"/g;
      let m;
      while ((m = re.exec(_html)) !== null) ids.push(m[1]);
      return ids.map((pid) => ({
        getAttribute: (k) => (k === 'data-profile' ? pid : null),
        onclick: null,
        onkeydown: null,
      }));
    },
  };
  return el;
}

const ids = [
  'brandIcon', 'headerMeta', 'btnInstallSel', 'btnUpdateAll', 'btnReinstall',
  'btnRefresh', 'btnExit', 'flashBanner', 'errorBanner', 'jobBanner',
  'loadingBox', 'catalogView', 'appsSection', 'selectionSummary',
  'btnSelectAll', 'btnClearSel', 'appsGrid', 'offlineSection', 'offlineGrid',
];
const elements = {};
for (const id of ids) elements[id] = makeEl(id);

const baseStatus = {
  manager_version: '9',
  manifest_state: 'ready',
  manifest_error: '',
  release_version: 'catalog',
  release_tag: 'catalog',
  jb_version: '18',
  jb_tag: 'v18',
  generated_at: '2026-12-27T00:00:00Z',
  installed_count: 1,
  updates_count: 0,
  profiles: [
    { id: 'nano-store', variant_of: '', app_name: 'Nano Store', author: 'victorgmbraga', title_id: 'WKMG00001', port: 18191, placement: 'media', hide_after_launch: false, summary: 'Store', release_version: '9', release_tag: 'v9', repo: 'victorgmbraga/ps5-nano-store', size: 1000000, installed: true, title_installed: true, legacy: false, installed_version: '9', update_available: false },
    { id: 'elfldr', variant_of: '', app_name: 'ELF Loader', author: 'John Törnblom', title_id: 'WKEL00001', port: 18185, placement: 'media', hide_after_launch: false, summary: 'elfldr', release_version: '0.28', release_tag: 'v0.28', repo: 'victorgmbraga/ps5-nano-store', size: 500000, installed: false, title_installed: false, legacy: false, installed_version: '', update_available: false },
  ],
  local_installed: [],
  job: { running: false, action: '', stage: '', total: 0, completed: 0, failed: 0, current_index: 0, current_id: '', current_name: '', bytes_done: 0, bytes_total: 0, summary: '', results: [] },
};

let statusMode = 'ok';
let iconsMode = 'ok';
let iconsFetchCount = 0;
let exitStatus = 409;
let closed = 0;
const timers = [];

const sandbox = {
  location: { search: '' },
  document: {
    getElementById: (id) => elements[id] || makeEl(id),
  },
  setTimeout: (fn, ms) => { timers.push({ fn, ms, cleared: false }); return timers.length; },
  clearTimeout: (id) => { if (timers[id - 1]) timers[id - 1].cleared = true; },
  close: () => { closed++; },
  encodeURIComponent,
  fetch: async (url) => {
    if (url === '/api/status') {
      if (statusMode === '500') return { ok: false, status: 500, json: async () => ({ ok: false, error: 'OOM' }) };
      return { ok: true, status: 200, json: async () => JSON.parse(JSON.stringify(baseStatus)) };
    }
    if (url === '/api/icons') {
      iconsFetchCount++;
      if (iconsMode === 'fail') {
        return { ok: false, status: 500, json: async () => ({ ok: false }) };
      }
      return {
        ok: true,
        status: 200,
        json: async () => ({
          schema: 1,
          icons: {
            'nano-store': '<svg viewBox="0 0 10 10"><rect width="10" height="10"/></svg>',
            'elfldr': '<svg><foreignObject>bad</foreignObject></svg>',
            'evil-icon': '<svg><script>alert(1)</script></svg>',
            'evil-js': '<svg><a href="javascript:alert(1)"></a></svg>',
            'evil-on': '<svg onload="alert(1)"></svg>',
            '__proto__': '<svg><rect/></svg>',
          },
        }),
      };
    }
    if (url === '/api/exit') {
      return {
        ok: exitStatus === 200,
        status: exitStatus,
        json: async () => (exitStatus === 200 ? { ok: true } : { ok: false, error: 'Cannot exit while an operation is running' }),
      };
    }
    return { ok: true, status: 200, json: async () => ({ ok: true }) };
  },
};
sandbox.window = sandbox;

const flush = async () => {
  for (let i = 0; i < 6; i++) await new Promise((r) => setImmediate(r));
};

(async () => {
  vm.createContext(sandbox);
  vm.runInContext(scriptSrc, sandbox);
  await flush();

  // Initial render + dynamic icon update wrote appsGrid once or twice; brandIcon updated to new SVG.
  assert(elements.appsGrid.innerHTML.includes('Nano Store'));
  assert(elements.brandIcon.src.includes(encodeURIComponent('<rect width="10" height="10"/>')), 'brandIcon must refresh from dynamic icons');
  assert(!elements.appsGrid.innerHTML.includes('alert(1)'), 'script-bearing SVG must never be accepted');
  assert(!elements.appsGrid.innerHTML.includes('foreignObject'), 'foreignObject SVG must never replace elfldr icon');
  assert.equal(Object.prototype.hasOwnProperty.call(Object.prototype, 'evil-icon'), false);
  // Prototype key lookup (e.g. profile id 'constructor') must fall back to default icon, never Function.toString
  baseStatus.profiles.push({
    id: 'constructor', variant_of: '', app_name: 'ProtoTest', author: 'test', title_id: 'WKPT00001',
    port: 18210, placement: 'media', hide_after_launch: false, summary: 'test', release_version: '1',
    release_tag: 'v1', repo: 'victorgmbraga/ps5-nano-store', size: 100, installed: false,
    title_installed: false, legacy: false, installed_version: '', update_available: false,
  });
  timers[timers.length - 1].fn();
  await flush();
  assert(!elements.appsGrid.innerHTML.includes('native%20code'), 'prototype property must never leak into icon data URI');
  baseStatus.profiles.pop();
  timers[timers.length - 1].fn();
  await flush();

  // Identical poll must NOT rewrite appsGrid.innerHTML (preserves PS5 controller focus!)
  const writesBefore = elements.appsGrid.htmlWrites;
  const pollTimer = timers[timers.length - 1];
  assert(pollTimer && !pollTimer.cleared);
  pollTimer.fn();
  await flush();
  assert.equal(elements.appsGrid.htmlWrites, writesBefore, 'unchanged status poll must not rewrite appsGrid.innerHTML');

  // Failing /api/icons on a new catalog stamp must retry at most once (no endless 4s loop)
  iconsMode = 'fail';
  iconsFetchCount = 0;
  baseStatus.generated_at = '2026-12-28T00:00:00Z';
  for (let i = 0; i < 4; i++) {
    timers[timers.length - 1].fn();
    await flush();
  }
  assert.equal(iconsFetchCount, 2, 'failed /api/icons must cap retries at 1 automatic retry per stamp');
  iconsMode = 'ok';

  // Transient HTTP 500 on /api/status must NOT wipe catalog state
  statusMode = '500';
  timers[timers.length - 1].fn();
  await flush();
  assert(!elements.catalogView.classList.contains('hidden'), 'HTTP 500 poll must keep existing catalog visible');
  statusMode = 'ok';

  // Select All -> updates Install Selected count, Clear Selection -> disables it
  elements.btnSelectAll.onclick();
  assert.equal(elements.btnInstallSel.textContent, 'Install Selected (2)');
  assert.equal(elements.btnInstallSel.disabled, false);
  elements.btnClearSel.onclick();
  assert.equal(elements.btnInstallSel.textContent, 'Install Selected');
  assert.equal(elements.btnInstallSel.disabled, true);

  // /api/exit 409 must show error flash without closing or exiting
  exitStatus = 409;
  elements.btnExit.onclick();
  await flush();
  assert.equal(closed, 0, '409 exit must not close browser');
  assert(elements.flashBanner.innerHTML.includes('Cannot exit while an operation is running'));

  // /api/exit 200 closes browser cleanly
  exitStatus = 200;
  elements.btnExit.onclick();
  await flush();
  assert.equal(closed, 1, '200 exit must close browser');
})().catch((e) => { console.error(e); process.exit(1); });
"""
        ui_proc = subprocess.run(["node", "-e", ui_test_js, js_path], capture_output=True, text=True)
        require(ui_proc.returncode == 0, f"Store UI behavioral test failed:\n{ui_proc.stderr}")

        ca_in = os.path.join(tmp, "ca.crt")
        with open(ca_in, "w", encoding="utf-8") as f:
            f.write("-----BEGIN CERTIFICATE-----\nTEST\n-----END CERTIFICATE-----\n")
        fs_in = os.path.join(tmp, "fs.elf")
        fs_payload = b"\x7fELF" + (b"FULLSCREEN-ELF-TEST" * 128)
        with open(fs_in, "wb") as f:
            f.write(fs_payload)
        html_out = os.path.join(tmp, "assets_index_html.h")
        ca_out = os.path.join(tmp, "assets_cacert_pem.h")
        fs_out = os.path.join(tmp, "assets_browser_fullscreen.h")
        rc = assets_main([
            "--html-in", html_in,
            "--html-out", html_out,
            "--ca-in", ca_in,
            "--ca-out", ca_out,
            "--fs-elf", fs_in,
            "--fs-out", fs_out,
        ])
        require(rc == 0, "assets_main returned non-zero")
        require(os.path.isfile(html_out) and os.path.isfile(ca_out) and os.path.isfile(fs_out), "asset headers missing")
        with open(html_out, "r", encoding="utf-8") as f:
            h_txt = f.read()
        require("assets_index_html[]" in h_txt and "assets_index_html_size" in h_txt, "bad html header")
        with open(ca_out, "r", encoding="utf-8") as f:
            c_txt = f.read()
        require("assets_cacert_pem[]" in c_txt and "assets_cacert_pem_size" in c_txt, "bad ca header")
        with open(fs_out, "r", encoding="utf-8") as f:
            f_txt = f.read()
        require(
            "assets_browser_fullscreen_z[]" in f_txt
            and "assets_browser_fullscreen_z_size" in f_txt
            and f"assets_browser_fullscreen_raw_size = {len(fs_payload)}u;" in f_txt,
            "bad browser fullscreen header",
        )

    icons_cat = build_icons_catalog()
    require(icons_cat["schema"] == 1 and len(icons_cat["icons"]) >= 10, "unexpected icons catalog size")


def main():
    test_release_manifest()
    test_decoupled_catalog_merge_and_icons()
    test_catalog_plan()
    test_store_assets_and_ui_js()
    print("Manifest, catalog planner, and Store asset tests passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())

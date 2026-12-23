#!/usr/bin/env python3
"""Tests for tools/gen_release_manifest.py and tools/gen_store_assets.py."""

import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

from gen_release_manifest import build_manifest, main as manifest_main
from gen_store_assets import ICON_MAP, build_inlined_html, main as assets_main
from profile_config import validate_all_profiles


def require(cond, msg):
    if not cond:
        raise AssertionError(msg)


def test_release_manifest():
    profiles = validate_all_profiles()
    with tempfile.TemporaryDirectory() as tmp:
        assets_dir = os.path.join(tmp, "release-assets")
        os.makedirs(assets_dir)

        expected_hashes = {}
        for idx, p in enumerate(profiles):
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
        require(len(manifest["profiles"]) == len(profiles), "profile count mismatch")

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

        require(by_id["ftpsrv"]["placement"] == "media", "ftpsrv placement must be media")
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


def test_store_assets_and_ui_js():
    html_in = os.path.join(ROOT, "frontend", "store", "index.html")
    html_bytes = build_inlined_html(html_in)
    html_text = html_bytes.decode("utf-8")

    require("/*[[ICONS_JSON]]*/" not in html_text, "ICONS_JSON placeholder was not replaced")
    for icon_id in ICON_MAP:
        require(f'"{icon_id}":"<svg' in html_text, f"missing inlined SVG for {icon_id}")
    require("X-WKALI-Request" in html_text, "Store UI must send X-WKALI-Request header")
    require("/api/install" in html_text and "/api/update-all" in html_text and "/api/uninstall" in html_text,
            "Store UI missing expected API routes")

    # Syntax-check the inline <script> block with Node.js.
    m = re.search(r"<script>([\s\S]*?)</script>", html_text)
    require(m is not None, "missing <script> tag in Store index.html")
    with tempfile.TemporaryDirectory() as tmp:
        js_path = os.path.join(tmp, "store_ui.js")
        with open(js_path, "w", encoding="utf-8") as f:
            f.write(m.group(1))
        proc = subprocess.run(["node", "--check", js_path], capture_output=True, text=True)
        require(proc.returncode == 0, f"Store UI JS syntax error:\n{proc.stderr}")

        ca_in = os.path.join(tmp, "ca.crt")
        with open(ca_in, "w", encoding="utf-8") as f:
            f.write("-----BEGIN CERTIFICATE-----\nTEST\n-----END CERTIFICATE-----\n")
        html_out = os.path.join(tmp, "assets_index_html.h")
        ca_out = os.path.join(tmp, "assets_cacert_pem.h")
        rc = assets_main([
            "--html-in", html_in,
            "--html-out", html_out,
            "--ca-in", ca_in,
            "--ca-out", ca_out,
        ])
        require(rc == 0, "assets_main returned non-zero")
        require(os.path.isfile(html_out) and os.path.isfile(ca_out), "asset headers missing")
        with open(html_out, "r", encoding="utf-8") as f:
            h_txt = f.read()
        require("assets_index_html[]" in h_txt and "assets_index_html_size" in h_txt, "bad html header")
        with open(ca_out, "r", encoding="utf-8") as f:
            c_txt = f.read()
        require("assets_cacert_pem[]" in c_txt and "assets_cacert_pem_size" in c_txt, "bad ca header")


def main():
    test_release_manifest()
    test_store_assets_and_ui_js()
    print("Manifest and Store asset tests passed.")
    return 0


if __name__ == "__main__":
    sys.exit(main())

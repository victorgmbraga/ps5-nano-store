#!/usr/bin/env python3
"""Generate release manifest.json consumed by PS5 Nano Store.

The manifest lists every built profile installer ELF in a release along with its
PS5 identity, variant family, payload summary, file size, SHA-256 digest, and
GitHub Release download URL so the on-console Nano Store can install and update
profiles online without needing GitHub API calls or hard-coded release catalogs.

Usage:
    python3 tools/gen_release_manifest.py \
        --assets-dir release-assets \
        --version 1 \
        --tag v1 \
        --repo victorgmbraga/ps5-nano-store \
        --output release-assets/manifest.json
"""

import argparse
import datetime
import hashlib
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

from profile_config import DEFAULT_PROFILE, validate_all_profiles


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def order_profiles(profiles):
    store_group = []
    others = []
    for p in profiles:
        if p["id"] == "nano-store":
            store_group.append(p)
        else:
            others.append(p)
    others.sort(key=lambda x: x["id"])
    return store_group + others


def payload_summary(profile, version=None):
    if profile["id"] == "nano-store":
        ver = f"v{version}" if version else "built-in"
        return f"Online app store, installer & updater ({ver})"
    parts = []
    for item in profile["payloads"]:
        tag = item.get("tag") or "local"
        parts.append(f"{item['name']} {tag}")
    return " + ".join(parts)


def build_manifest(assets_dir, version, tag, repo, profiles=None, generated_at=None):
    if profiles is None:
        profiles = order_profiles(validate_all_profiles())
    else:
        profiles = order_profiles(profiles)

    generated_at = generated_at or (
        datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    )

    entries = []
    for p in profiles:
        elf_name = f"{p['elf_prefix']}_v{version}.elf"
        elf_path = os.path.join(assets_dir, elf_name)
        if not os.path.isfile(elf_path):
            continue
        size = os.path.getsize(elf_path)
        digest = sha256_file(elf_path)
        placement = "games" if (p.get("display_location") == 138) else "media"
        entries.append(
            {
                "id": p["id"],
                "variant_of": p.get("variant_of") or "",
                "app_name": p["app_name"],
                "title_id": p["title_id"],
                "port": p["port"],
                "thread_name": p["thread_name"],
                "placement": placement,
                "hide_after_launch": bool(p.get("hide_after_launch", False)),
                "summary": payload_summary(p, version=version),
                "elf": elf_name,
                "sha256": digest,
                "size": size,
                "url": f"https://github.com/{repo}/releases/download/{tag}/{elf_name}",
            }
        )

    if not entries:
        raise SystemExit(f"Error: no matching profile ELFs found in {assets_dir} for version {version!r}")

    store_elf = f"nano-store_v{version}.elf"
    store_path = os.path.join(assets_dir, store_elf)
    store_info = None
    if os.path.isfile(store_path):
        store_info = {
            "elf": store_elf,
            "sha256": sha256_file(store_path),
            "size": os.path.getsize(store_path),
            "url": f"https://github.com/{repo}/releases/download/{tag}/{store_elf}",
        }

    manifest = {
        "schema": 1,
        "version": str(version),
        "tag": str(tag),
        "repo": str(repo),
        "generated_at": generated_at,
        "profiles": entries,
    }
    if store_info is not None:
        manifest["store"] = store_info
    return manifest


def main(argv=None):
    parser = argparse.ArgumentParser(description="Generate PS5 Nano Store release manifest.json.")
    parser.add_argument("--assets-dir", required=True, help="Directory containing built release ELFs.")
    parser.add_argument("--version", required=True, help="Release version string (without leading v).")
    parser.add_argument("--tag", required=True, help="GitHub release tag (e.g. v1).")
    parser.add_argument("--repo", default="victorgmbraga/ps5-nano-store", help="GitHub owner/repo.")
    parser.add_argument("--output", required=True, help="Output path for manifest.json.")
    args = parser.parse_args(argv)

    manifest = build_manifest(
        assets_dir=args.assets_dir,
        version=args.version,
        tag=args.tag,
        repo=args.repo,
    )
    os.makedirs(os.path.dirname(os.path.abspath(args.output)), exist_ok=True)
    with open(args.output, "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")

    print(
        f"Generated {args.output} ({len(manifest['profiles'])} profiles, tag={args.tag})"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Generate release manifest.json and dynamic icons.json consumed by PS5 Nano Store.

Supports both full builds and decoupled incremental catalog updates:
  - Utility profiles use their own per-app upstream version (e.g. `0.28`,
    `1.18`) and live under the fixed `catalog` GitHub release tag, so updating
    one app only rebuilds and updates that single entry.
  - `nano-store` uses its sequential Store release version/tag (e.g. `3`/`v3`)
    and points to its versioned release asset (`v3/nano-store-shortcut_v3.elf`).
  - Passing `--existing-manifest` preserves untouched profiles from the current
    catalog while replacing only the profiles present in `--assets-dir`, and
    optionally writes superseded `catalog` ELF filenames to `--obsolete-out`
    for cleanup.
  - Passing `--icons-output` emits `icons.json` with inline SVG artwork for
    every checked-in profile (plus `nano-jb` and default `icon`) so newly added
    catalog apps render crisp icons without updating the Store binary.
"""

import argparse
import datetime
import hashlib
import json
import os
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

from profile_config import validate_all_profiles


def _write_text_atomic(path, text):
    parent = os.path.dirname(os.path.abspath(path))
    os.makedirs(parent, exist_ok=True)
    fd, tmp_path = tempfile.mkstemp(prefix=".tmp-", dir=parent)
    try:
        with os.fdopen(fd, "w", encoding="utf-8") as f:
            f.write(text)
        os.chmod(tmp_path, 0o644)
        os.replace(tmp_path, path)
    except BaseException:
        try:
            os.unlink(tmp_path)
        except OSError:
            pass
        raise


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
        if p.get("kind", "shortcut") != "shortcut":
            continue
        if p["id"] == "nano-store":
            store_group.append(p)
        else:
            others.append(p)
    others.sort(key=lambda x: x["id"])
    return store_group + others


def order_packages(profiles):
    pkgs = [p for p in profiles if p.get("kind") == "homebrew_zip"]
    pkgs.sort(key=lambda x: x["id"])
    return pkgs


def profile_author(profile, repo=""):
    author = str(profile.get("author") or "").strip()
    if author:
        return author
    if repo and "/" in str(repo):
        return str(repo).split("/", 1)[0].strip()
    return ""


def payload_summary(profile, version=None):
    explicit = str(profile.get("summary") or "").strip()
    if explicit:
        return explicit
    if profile.get("kind") == "homebrew_zip":
        pkg = profile.get("package") or {}
        tag = pkg.get("tag") or ""
        return f"{pkg.get('name') or profile['app_name']} {tag}".strip()
    if profile["id"] == "nano-store":
        ver = f"v{version}" if version else "built-in"
        return f"Online app store, installer & updater ({ver})"
    parts = []
    for item in profile["payloads"]:
        tag = item.get("tag") or "local"
        parts.append(f"{item['name']} {tag}")
    return " + ".join(parts)


def _format_tag(ver):
    if not ver:
        return ""
    return ver if ver[0] in ("v", "V") else f"v{ver}"


def _read_svg(path):
    with open(path, "r", encoding="utf-8") as sf:
        svg = sf.read().strip()
        if svg.startswith("<?xml"):
            idx = svg.find("?>")
            if idx != -1:
                svg = svg[idx + 2 :].strip()
    return svg


def build_icons_catalog(profiles=None):
    if profiles is None:
        profiles = validate_all_profiles()

    icons = {}
    static_extras = {
        "icon": os.path.join(ROOT, "assets", "icon.svg"),
        "nano-jb": os.path.join(ROOT, "assets", "kstuff-ng-icon.svg"),
        "nano-manager": os.path.join(ROOT, "assets", "nano-store-icon.svg"),
    }
    for key, path in static_extras.items():
        if os.path.isfile(path) and path.lower().endswith(".svg"):
            icons[key] = _read_svg(path)

    for p in profiles:
        icon_path = p.get("icon_path") or ""
        if icon_path and os.path.isfile(icon_path) and icon_path.lower().endswith(".svg"):
            icons[p["id"]] = _read_svg(icon_path)

    return {"schema": 1, "icons": dict(sorted(icons.items()))}


def _find_profile_elf(assets_dir, elf_prefix, candidates):
    if not assets_dir or not os.path.isdir(assets_dir):
        return None, None
    for ver in candidates:
        if not ver:
            continue
        name = f"{elf_prefix}_v{ver}.elf"
        path = os.path.join(assets_dir, name)
        if os.path.isfile(path):
            return name, path
    return None, None


def build_manifest(
    assets_dir,
    version,
    tag,
    repo,
    profiles=None,
    generated_at=None,
    existing_manifest=None,
    catalog_tag=None,
    store_version=None,
    store_tag=None,
    obsolete_out=None,
):
    raw_profiles = validate_all_profiles() if profiles is None else list(profiles)
    shortcut_profiles = order_profiles(raw_profiles)
    package_profiles = order_packages(raw_profiles)

    generated_at = generated_at or (
        datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    )

    existing_by_id = {}
    existing_store = None
    if existing_manifest:
        for item in existing_manifest.get("profiles") or []:
            if isinstance(item, dict) and item.get("id"):
                existing_by_id[item["id"]] = item
        if isinstance(existing_manifest.get("store"), dict):
            existing_store = existing_manifest["store"]

    decoupled = bool(catalog_tag)
    effective_store_ver = str(store_version or ("" if decoupled else version) or "")
    effective_store_tag = str(
        store_tag or (_format_tag(effective_store_ver) if effective_store_ver else "") or tag
    )
    if decoupled and not effective_store_ver and "nano-store" in existing_by_id:
        effective_store_ver = str(existing_by_id["nano-store"].get("version") or "")
        effective_store_tag = str(existing_by_id["nano-store"].get("tag") or _format_tag(effective_store_ver))

    entries = []
    obsolete_catalog_elfs = []
    current_ids = {p["id"] for p in shortcut_profiles}

    for p in shortcut_profiles:
        pid = p["id"]
        is_store = pid == "nano-store"
        placement = "games" if (p.get("display_location") == 138) else "media"

        if is_store:
            target_ver = effective_store_ver or str(version)
            release_tag = effective_store_tag or str(tag)
            candidates = [target_ver, str(version)]
        elif decoupled:
            target_ver = p.get("app_version") or str(version)
            release_tag = catalog_tag
            candidates = [target_ver]
        else:
            target_ver = str(version)
            release_tag = str(tag)
            candidates = [str(version)]

        elf_name, elf_path = _find_profile_elf(assets_dir, p["elf_prefix"], candidates)
        prev = existing_by_id.get(pid)

        if elf_name and elf_path:
            size = os.path.getsize(elf_path)
            digest = sha256_file(elf_path)
            entry_tag = _format_tag(target_ver) if is_store else (
                _format_tag(target_ver) if decoupled else release_tag
            )
            url = f"https://github.com/{repo}/releases/download/{release_tag}/{elf_name}"
            if (
                decoupled
                and not is_store
                and prev
                and prev.get("elf")
                and prev["elf"] != elf_name
                and f"/releases/download/{catalog_tag}/" in str(prev.get("url") or "")
            ):
                obsolete_catalog_elfs.append(prev["elf"])
            reused_prev = False
        elif prev and prev.get("elf") and prev.get("sha256") and prev.get("url") and prev.get("size") is not None:
            elf_name = prev["elf"]
            size = int(prev["size"])
            digest = prev["sha256"]
            url = prev["url"]
            target_ver = str(prev.get("version") or target_ver)
            entry_tag = str(prev.get("tag") or _format_tag(target_ver))
            reused_prev = True
        else:
            continue

        entries.append(
            {
                "id": pid,
                "variant_of": (prev.get("variant_of") if reused_prev and "variant_of" in prev else p.get("variant_of")) or "",
                "app_name": prev["app_name"] if reused_prev and prev.get("app_name") else p["app_name"],
                "author": prev["author"] if reused_prev and prev.get("author") else profile_author(p, repo=repo),
                "title_id": prev["title_id"] if reused_prev and prev.get("title_id") else p["title_id"],
                "port": int(prev["port"]) if reused_prev and prev.get("port") is not None else p["port"],
                "thread_name": prev["thread_name"] if reused_prev and prev.get("thread_name") else p["thread_name"],
                "placement": prev["placement"] if reused_prev and prev.get("placement") else placement,
                "hide_after_launch": bool(prev["hide_after_launch"]) if reused_prev and "hide_after_launch" in prev else bool(p.get("hide_after_launch", False)),
                "summary": prev["summary"] if reused_prev and prev.get("summary") else payload_summary(p, version=target_ver),
                "version": target_ver,
                "tag": entry_tag,
                "repo": str(prev.get("repo") or repo) if reused_prev else str(repo),
                "elf": elf_name,
                "sha256": digest,
                "size": size,
                "url": url,
            }
        )

    # Mark ELFs from removed catalog profiles as obsolete for cleanup.
    if decoupled and existing_by_id:
        for old_id, prev in existing_by_id.items():
            if (
                old_id not in current_ids
                and prev.get("elf")
                and f"/releases/download/{catalog_tag}/" in str(prev.get("url") or "")
            ):
                obsolete_catalog_elfs.append(prev["elf"])

    if not entries:
        raise SystemExit(
            f"Error: no matching profile ELFs found in {assets_dir} (or existing manifest) for version {version!r}"
        )

    store_ver_for_bin = effective_store_ver or str(version)
    store_tag_for_bin = effective_store_tag or str(tag)
    store_elf_name, store_elf_path = _find_profile_elf(
        assets_dir, "nano-store", [store_ver_for_bin, str(version)]
    )
    store_info = None
    if store_elf_name and store_elf_path:
        store_info = {
            "elf": store_elf_name,
            "version": store_ver_for_bin,
            "tag": store_tag_for_bin,
            "sha256": sha256_file(store_elf_path),
            "size": os.path.getsize(store_elf_path),
            "url": f"https://github.com/{repo}/releases/download/{store_tag_for_bin}/{store_elf_name}",
        }
    elif existing_store:
        store_info = existing_store

    package_entries = []
    for p in package_profiles:
        pkg = p["package"]
        raw_tag = str(pkg["tag"] or "")
        fallback_ver = raw_tag[1:] if len(raw_tag) > 1 and raw_tag[0] in ("v", "V") and raw_tag[1].isdigit() else raw_tag
        target_ver = p.get("app_version") or fallback_ver
        package_entries.append(
            {
                "id": p["id"],
                "kind": "homebrew_zip",
                "app_name": p["app_name"],
                "author": profile_author(p, repo=pkg["repo"]),
                "title_id": p["title_id"],
                "placement": p.get("placement") or "games",
                "summary": payload_summary(p, version=target_ver),
                "version": target_ver,
                "tag": pkg["tag"],
                "repo": pkg["repo"],
                "asset": pkg["asset"],
                "sha256": pkg["sha256"],
                "size": int(pkg["size"]),
                "url": pkg["url"],
                "install_dir": pkg["install_dir"],
                "zip_root": pkg["zip_root"],
            }
        )

    manifest = {
        "schema": 1,
        "version": str(version),
        "tag": str(tag),
        "repo": str(repo),
        "generated_at": generated_at,
        "profiles": entries,
    }
    if package_entries:
        manifest["packages"] = package_entries
    if store_info is not None:
        manifest["store"] = store_info

    if obsolete_out is not None:
        unique_obsolete = sorted(set(obsolete_catalog_elfs))
        _write_text_atomic(
            obsolete_out,
            "".join(f"{item}\n" for item in unique_obsolete),
        )

    return manifest


def main(argv=None):
    parser = argparse.ArgumentParser(description="Generate PS5 Nano Store release manifest.json and icons.json.")
    parser.add_argument("--assets-dir", required=True, help="Directory containing newly built ELFs.")
    parser.add_argument("--version", required=True, help="Top-level manifest version string (e.g. '3' or 'catalog').")
    parser.add_argument("--tag", required=True, help="Top-level GitHub release tag (e.g. 'v3' or 'catalog').")
    parser.add_argument("--repo", default="victorgmbraga/ps5-nano-store", help="GitHub owner/repo.")
    parser.add_argument("--output", required=True, help="Output path for manifest.json.")
    parser.add_argument("--existing-manifest", default=None, help="Existing manifest.json to merge untouched profiles from.")
    parser.add_argument("--catalog-tag", default=None, help="Fixed catalog release tag (e.g. 'catalog') for per-app decoupled mode.")
    parser.add_argument("--store-version", default=None, help="Store release version (without leading v) for nano-store entry.")
    parser.add_argument("--store-tag", default=None, help="Store release tag (e.g. 'v3') for nano-store entry.")
    parser.add_argument("--icons-output", default=None, help="Optional output path for dynamic icons.json.")
    parser.add_argument("--obsolete-out", default=None, help="Optional output file listing superseded catalog ELF filenames.")
    args = parser.parse_args(argv)

    existing = None
    if args.existing_manifest and os.path.isfile(args.existing_manifest):
        with open(args.existing_manifest, "r", encoding="utf-8") as f:
            existing = json.load(f)

    manifest = build_manifest(
        assets_dir=args.assets_dir,
        version=args.version,
        tag=args.tag,
        repo=args.repo,
        existing_manifest=existing,
        catalog_tag=args.catalog_tag,
        store_version=args.store_version,
        store_tag=args.store_tag,
        obsolete_out=args.obsolete_out,
    )
    _write_text_atomic(args.output, json.dumps(manifest, indent=2) + "\n")

    if args.icons_output:
        icons_cat = build_icons_catalog()
        _write_text_atomic(args.icons_output, json.dumps(icons_cat, separators=(",", ":")) + "\n")
        print(
            f"Generated {args.icons_output} ({len(icons_cat['icons'])} SVG icons)"
        )

    pkg_count = len(manifest.get("packages") or [])
    print(
        f"Generated {args.output} ({len(manifest['profiles'])} profiles, {pkg_count} packages, tag={args.tag})"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())

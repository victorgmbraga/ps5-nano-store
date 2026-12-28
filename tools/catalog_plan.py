#!/usr/bin/env python3
"""Plan incremental catalog builds and render GitHub release notes for `catalog`.

Subcommands:
    catalog_plan.py --catalog-diff [--mode changed|all|<id>]
                                   [--changed-files-file <path>]
                                   [--existing-manifest <path>]
                                   [--catalog-tag catalog]
                                   [--github-output <path>]

    catalog_plan.py --release-plan [--changed-files-file <path>]
                                   [--existing-manifest <path>]
                                   [--rebuild-catalog auto|true|false]
                                   [--catalog-tag catalog]
                                   [--github-output <path>]

    catalog_plan.py --catalog-notes <manifest.json>
                                    --repo <owner/repo>
                                    [--catalog-tag catalog]
                                    [--sha <commit>]
                                    [--output <path>]
"""

import argparse
import json
import os
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

from profile_config import validate_all_profiles

ENGINE_PATH_PREFIXES = (
    "src/",
    "include/",
    "launcher/",
    "frontend/autoloader/",
    "frontend/installer-page/",
    "frontend/pointer/",
    "third_party/",
)

ENGINE_EXACT_PATHS = {
    "Makefile",
    "Dockerfile.sdk",
    "build_release.sh",
    "assets/param.json.template",
    "tools/build_launcher.sh",
    "tools/build_modular_page.py",
    "tools/build_sdk_deps.sh",
    "tools/download_deps.sh",
    "tools/download_sqlite.sh",
    "tools/gen_file_registry.py",
    "tools/gen_icons.py",
    "tools/gen_version.py",
    "tools/profile_config.py",
}


def normalize_path(path):
    p = str(path or "").strip().replace("\\", "/")
    while p.startswith("./"):
        p = p[2:]
    return p


def is_engine_path(path):
    norm = normalize_path(path)
    if not norm:
        return False
    if norm in ENGINE_EXACT_PATHS:
        return True
    return any(norm.startswith(prefix) for prefix in ENGINE_PATH_PREFIXES)


def _repo_rel(path):
    try:
        rel = os.path.relpath(path, ROOT)
    except ValueError:
        rel = path
    return normalize_path(rel)


def _utility_profiles(profiles=None):
    all_profiles = validate_all_profiles() if profiles is None else list(profiles)
    utils = [
        p for p in all_profiles
        if p.get("kind", "shortcut") == "shortcut" and p["id"] != "nano-store"
    ]
    utils.sort(key=lambda p: p["id"])
    return utils


def _package_profiles(profiles=None):
    all_profiles = validate_all_profiles() if profiles is None else list(profiles)
    pkgs = [p for p in all_profiles if p.get("kind") == "homebrew_zip"]
    pkgs.sort(key=lambda p: p["id"])
    return pkgs


def plan_catalog_update(
    mode="changed",
    changed_files=None,
    existing_manifest=None,
    catalog_tag="catalog",
    profiles=None,
):
    """Determine which utility profiles must be rebuilt for the `catalog` release."""
    utils = _utility_profiles(profiles)
    pkgs = _package_profiles(profiles)
    util_by_id = {p["id"]: p for p in utils}
    pkg_by_id = {p["id"]: p for p in pkgs}
    changed_set = {normalize_path(f) for f in (changed_files or []) if normalize_path(f)}

    mode_clean = (mode or "changed").strip()
    if mode_clean == "all":
        return {
            "profiles": [p["id"] for p in utils],
            "packages": [p["id"] for p in pkgs],
            "removed": [],
            "svg_changed": False,
            "needs_publish": True,
            "reason": "all",
        }

    if mode_clean != "changed":
        if mode_clean in pkg_by_id:
            return {
                "profiles": [],
                "packages": [mode_clean],
                "removed": [],
                "svg_changed": False,
                "needs_publish": True,
                "reason": "single-package",
            }
        if mode_clean not in util_by_id:
            valid = ", ".join(sorted(list(util_by_id) + list(pkg_by_id)))
            raise SystemExit(
                f"Error: unknown utility profile {mode_clean!r}. Valid catalog profiles: {valid}"
            )
        return {
            "profiles": [mode_clean],
            "packages": [],
            "removed": [],
            "svg_changed": False,
            "needs_publish": True,
            "reason": "single",
        }

    if not existing_manifest:
        return {
            "profiles": [p["id"] for p in utils],
            "packages": [p["id"] for p in pkgs],
            "removed": [],
            "svg_changed": False,
            "needs_publish": True,
            "reason": "bootstrap",
        }

    existing_by_id = {}
    for item in existing_manifest.get("profiles") or []:
        if isinstance(item, dict) and item.get("id"):
            existing_by_id[item["id"]] = item

    existing_pkg_by_id = {}
    for item in existing_manifest.get("packages") or []:
        if isinstance(item, dict) and item.get("id"):
            existing_pkg_by_id[item["id"]] = item

    catalog_url_frag = f"/releases/download/{catalog_tag}/"
    to_build = []
    for p in utils:
        pid = p["id"]
        rel_profile = _repo_rel(p["source_path"])
        rel_icon = _repo_rel(p["icon_path"])
        prev = existing_by_id.get(pid)
        expected_ver = str(p.get("app_version") or "")

        needs_build = False
        if rel_profile in changed_set or rel_icon in changed_set:
            needs_build = True
        elif prev is None:
            needs_build = True
        elif expected_ver and str(prev.get("version") or "") != expected_ver:
            needs_build = True
        elif catalog_url_frag not in str(prev.get("url") or ""):
            needs_build = True

        if needs_build:
            to_build.append(pid)

    changed_packages = []
    for p in pkgs:
        pid = p["id"]
        rel_profile = _repo_rel(p["source_path"])
        rel_icon = _repo_rel(p["icon_path"])
        prev = existing_pkg_by_id.get(pid)
        pkg = p["package"]
        expected_ver = str(p.get("app_version") or "")

        pkg_dirty = False
        if rel_profile in changed_set or rel_icon in changed_set:
            pkg_dirty = True
        elif prev is None:
            pkg_dirty = True
        elif expected_ver and str(prev.get("version") or "") != expected_ver:
            pkg_dirty = True
        elif str(prev.get("sha256") or "").lower() != str(pkg.get("sha256") or "").lower():
            pkg_dirty = True
        elif str(prev.get("url") or "") != str(pkg.get("url") or ""):
            pkg_dirty = True

        if pkg_dirty:
            changed_packages.append(pid)

    removed = sorted(
        [
            old_id
            for old_id in existing_by_id
            if old_id != "nano-store" and old_id not in util_by_id
        ]
        + [
            old_id
            for old_id in existing_pkg_by_id
            if old_id not in pkg_by_id
        ]
    )
    svg_changed = any(
        f.startswith("assets/") and f.endswith(".svg") and f != "assets/nano-store-icon.svg"
        for f in changed_set
    )
    needs_publish = bool(to_build or changed_packages or removed or svg_changed)
    if to_build:
        reason = "changed"
    elif changed_packages:
        reason = "packages"
    elif removed:
        reason = "cleanup"
    elif svg_changed:
        reason = "icons"
    else:
        reason = "up-to-date"

    return {
        "profiles": to_build,
        "packages": changed_packages,
        "removed": removed,
        "svg_changed": svg_changed,
        "needs_publish": needs_publish,
        "reason": reason,
    }


def plan_store_release(
    changed_files=None,
    existing_manifest=None,
    rebuild_catalog="auto",
    catalog_tag="catalog",
    profiles=None,
):
    """Determine which utility profiles (if any) a Store release must also rebuild."""
    utils = _utility_profiles(profiles)
    changed_set = {normalize_path(f) for f in (changed_files or []) if normalize_path(f)}
    engine_changed = any(is_engine_path(f) for f in changed_set)
    mode = (rebuild_catalog or "auto").strip().lower()
    if mode not in ("auto", "true", "false"):
        raise SystemExit(f"Error: invalid rebuild_catalog value {rebuild_catalog!r}")

    diff = plan_catalog_update(
        mode="changed",
        changed_files=changed_set,
        existing_manifest=existing_manifest,
        catalog_tag=catalog_tag,
        profiles=profiles,
    )

    if mode == "true":
        return {
            "catalog_profiles": [p["id"] for p in utils],
            "engine_changed": engine_changed,
            "removed": diff["removed"],
            "reason": "forced",
        }
    if not existing_manifest:
        return {
            "catalog_profiles": [p["id"] for p in utils],
            "engine_changed": engine_changed,
            "removed": [],
            "reason": "bootstrap",
        }
    if mode == "auto" and engine_changed:
        return {
            "catalog_profiles": [p["id"] for p in utils],
            "engine_changed": True,
            "removed": diff["removed"],
            "reason": "engine-changed",
        }

    return {
        "catalog_profiles": diff["profiles"],
        "engine_changed": engine_changed,
        "removed": diff["removed"],
        "reason": "changed-utils" if diff["profiles"] else "store-only",
    }


def _fmt_ver(ver):
    v = str(ver or "").strip()
    if not v:
        return "—"
    return v if v[0] in ("v", "V") else f"v{v}"


def render_catalog_notes(manifest, repo, catalog_tag="catalog", sha=None):
    """Render clean Markdown release notes for the mutable `catalog` release."""
    profiles = manifest.get("profiles") or []
    store_entry = next((p for p in profiles if p.get("id") == "nano-store"), None)
    util_entries = [p for p in profiles if p.get("id") != "nano-store"]
    has_pswloader = any(p.get("id") == "pswloader" for p in util_entries)
    ref_for_links = sha or "main"

    lines = [
        "Rolling per-app catalog for **PS5 Nano Store**.",
        "",
        "Each utility shortcut below is versioned independently from PS5 Nano Store releases, so adding or updating an app only rebuilds that app's installer ELF.",
        "",
        "## Catalog Metadata",
        "",
        f"- Manifest: [manifest.json](https://github.com/{repo}/releases/download/{catalog_tag}/manifest.json)",
        f"- Dynamic icons: [icons.json](https://github.com/{repo}/releases/download/{catalog_tag}/icons.json)",
    ]
    if store_entry:
        store_tag = store_entry.get("tag") or _fmt_ver(store_entry.get("version"))
        lines.append(
            f"- Latest PS5 Nano Store release: [{store_tag}](https://github.com/{repo}/releases/tag/{store_tag})"
        )
    if manifest.get("generated_at"):
        lines.append(f"- Last updated: `{manifest['generated_at']}`")

    lines.extend([
        "",
        "## Utility Shortcuts",
        "",
        "| Profile | Homescreen App | Version | Developer | Title ID | Installer ELF |",
        "|---|---|---|---|---|---|",
    ])
    for p in util_entries:
        pid = p.get("id", "")
        name = p.get("app_name", "")
        ver = _fmt_ver(p.get("version"))
        author = p.get("author", "") or "—"
        tid = p.get("title_id", "")
        elf = p.get("elf", "")
        url = p.get("url", "")
        lines.append(f"| `{pid}` | {name} | `{ver}` | {author} | `{tid}` | [{elf}]({url}) |")

    pkg_entries = manifest.get("packages") or []
    if pkg_entries:
        lines.extend([
            "",
            "## Native PS5 Homebrew Packages",
            "",
            "Installed directly by **PS5 Nano Store** to `/data/homebrew/<TITLE_ID>` (`0777`, mounted by ShadowMountPlus) from verified upstream GitHub releases:",
            "",
            "| Profile | App | Version | Developer | Title ID | Upstream Archive |",
            "|---|---|---|---|---|---|",
        ])
        for p in pkg_entries:
            pid = p.get("id", "")
            name = p.get("app_name", "")
            ver = _fmt_ver(p.get("version"))
            author = p.get("author", "") or "—"
            tid = p.get("title_id", "")
            asset = p.get("asset", "")
            url = p.get("url", "")
            lines.append(f"| `{pid}` | {name} | `{ver}` | {author} | `{tid}` | [{asset}]({url}) |")

    lines.extend([
        "",
        "## Licenses & Third-Party Notices",
        "",
        f"The installer and launcher components are licensed under [GPL-3.0](https://github.com/{repo}/blob/{ref_for_links}/LICENSE). "
        f"Corresponding source links and full notices for all bundled payloads are listed in [THIRD_PARTY_NOTICES.md](https://github.com/{repo}/blob/{ref_for_links}/THIRD_PARTY_NOTICES.md).",
    ])
    if has_pswloader:
        lines.extend([
            "",
            "> **PSWloader Notice (`PolyForm-Noncommercial-1.0.0`, noncommercial use only):**",
            "> `Required Notice: Copyright (c) 2026, the authors of PSWloader (https://github.com/mr-Native/PSWloader)`",
            "> License terms: https://polyformproject.org/licenses/noncommercial/1.0.0",
        ])

    return "\n".join(lines) + "\n"


def _read_lines(path):
    if not path or not os.path.isfile(path):
        return []
    with open(path, "r", encoding="utf-8") as f:
        return [line.strip() for line in f if line.strip()]


def _read_json(path):
    if not path or not os.path.isfile(path):
        return None
    with open(path, "r", encoding="utf-8") as f:
        return json.load(f)


def _write_github_output(path, kv):
    with open(path, "a", encoding="utf-8") as f:
        for k, v in kv.items():
            f.write(f"{k}={v}\n")


def main(argv=None):
    parser = argparse.ArgumentParser(description="PS5 Nano Store catalog build planner.")
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--catalog-diff", action="store_true", help="Plan incremental catalog.yml build.")
    group.add_argument("--release-plan", action="store_true", help="Plan utility rebuilds for a Store release.")
    group.add_argument("--catalog-notes", metavar="MANIFEST", help="Render catalog release notes from manifest.json.")

    parser.add_argument("--mode", default="changed", help="Catalog mode: changed, all, or profile id.")
    parser.add_argument("--rebuild-catalog", default="auto", help="Release mode: auto, true, or false.")
    parser.add_argument("--changed-files-file", default=None, help="File listing changed paths (one per line).")
    parser.add_argument("--existing-manifest", default=None, help="Existing catalog manifest.json path.")
    parser.add_argument("--catalog-tag", default="catalog", help="Catalog GitHub release tag.")
    parser.add_argument("--repo", default="victorgmbraga/ps5-nano-store", help="GitHub owner/repo.")
    parser.add_argument("--sha", default=None, help="Commit SHA for release note links.")
    parser.add_argument("--output", default=None, help="Write notes or JSON to file instead of stdout.")
    parser.add_argument("--github-output", default=None, help="Append key=value outputs to GITHUB_OUTPUT.")
    args = parser.parse_args(argv)

    if args.catalog_notes:
        manifest = _read_json(args.catalog_notes)
        if not manifest:
            raise SystemExit(f"Error: manifest not found: {args.catalog_notes}")
        md = render_catalog_notes(manifest, repo=args.repo, catalog_tag=args.catalog_tag, sha=args.sha)
        if args.output:
            with open(args.output, "w", encoding="utf-8") as f:
                f.write(md)
        else:
            sys.stdout.write(md)
        return 0

    changed = _read_lines(args.changed_files_file)
    existing = _read_json(args.existing_manifest)

    if args.catalog_diff:
        plan = plan_catalog_update(
            mode=args.mode,
            changed_files=changed,
            existing_manifest=existing,
            catalog_tag=args.catalog_tag,
        )
        if args.github_output:
            _write_github_output(
                args.github_output,
                {
                    "profiles": " ".join(plan["profiles"]),
                    "removed": " ".join(plan["removed"]),
                    "needs_publish": "true" if plan["needs_publish"] else "false",
                    "reason": plan["reason"],
                },
            )
    else:
        plan = plan_store_release(
            changed_files=changed,
            existing_manifest=existing,
            rebuild_catalog=args.rebuild_catalog,
            catalog_tag=args.catalog_tag,
        )
        if args.github_output:
            _write_github_output(
                args.github_output,
                {
                    "catalog_profiles": " ".join(plan["catalog_profiles"]),
                    "engine_changed": "true" if plan["engine_changed"] else "false",
                    "removed": " ".join(plan["removed"]),
                    "reason": plan["reason"],
                },
            )

    text = json.dumps(plan, indent=2) + "\n"
    if args.output:
        with open(args.output, "w", encoding="utf-8") as f:
            f.write(text)
    else:
        sys.stdout.write(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())

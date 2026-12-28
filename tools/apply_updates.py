#!/usr/bin/env python3
"""Download, verify, and apply upstream payload updates to profiles/*.json and README.md.

Intended for automated Pull Request workflows (.github/workflows/check-updates.yml)
and local maintenance:
  1. Queries GitHub Releases for checked-in utility profiles using tools/check_updates.py
     (ignoring prereleases unless the profile is already pinned to one or
     --include-prereleases is passed).
  2. Downloads each updated release asset over HTTPS into a temporary directory,
     computes its SHA-256 (cross-checking against GitHub's asset digest when
     provided), and validates that the payload is a 64-bit little-endian x86_64
     ELF binary (supporting bare .elf assets and .zip archives with archive_member).
  3. Updates profiles/<id>.json and matching version labels in README.md, then
     re-validates all profiles via tools/profile_config.py.
  4. Optionally writes a Markdown PR description (--summary-out) and JSON report
     (--json-out).
"""

import argparse
import hashlib
import json
import os
import re
import struct
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request
import zipfile
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

import check_updates
from profile_config import validate_all_profiles

MAX_DOWNLOAD_BYTES = 32 * 1024 * 1024
MAX_HOMEBREW_ZIP_BYTES = 256 * 1024 * 1024
MAX_ZIP_ENTRY_UNCOMP = 128 * 1024 * 1024
MAX_ZIP_TOTAL_UNCOMP = 512 * 1024 * 1024
ELF_MAGIC = b"\x7fELF"
ELFCLASS64 = 2
ELFDATA2LSB = 1
EM_X86_64 = 62


class _HttpsOnlyRedirectHandler(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        if not str(newurl).lower().startswith("https://"):
            raise ValueError(f"Refusing non-HTTPS redirect target: {newurl}")
        new_req = super().redirect_request(req, fp, code, msg, headers, newurl)
        if new_req is not None and req is not None:
            old_host = urllib.parse.urlparse(req.full_url).netloc.lower()
            new_host = urllib.parse.urlparse(str(newurl)).netloc.lower()
            if old_host != new_host:
                new_req.headers.pop("Authorization", None)
                new_req.unredirected_hdrs.pop("Authorization", None)
        return new_req


_HTTPS_OPENER = urllib.request.build_opener(_HttpsOnlyRedirectHandler)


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


def _read_zip_member_limited(zf, info, max_bytes, label):
    """Read a ZIP member with a real streaming uncompressed byte cap (verifying CRC-32)."""
    chunks = []
    total = 0
    with zf.open(info, "r") as stream:
        while True:
            chunk = stream.read(1 << 16)
            if not chunk:
                break
            total += len(chunk)
            if total > max_bytes:
                raise ValueError(f"{label}: decompressed member {info.filename!r} exceeds {max_bytes} bytes limit")
            chunks.append(chunk)
    return b"".join(chunks)


def sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


def validate_ps5_elf(data, label="payload"):
    """Verify minimal ELF64 little-endian x86_64 header sanity for a PS5 payload."""
    if not isinstance(data, (bytes, bytearray)) or len(data) < 64:
        raise ValueError(f"{label}: file too small to be an ELF ({len(data)} bytes)")
    if len(data) > MAX_DOWNLOAD_BYTES:
        raise ValueError(f"{label}: exceeds 32 MiB cap ({len(data)} bytes)")
    if data[:4] != ELF_MAGIC:
        raise ValueError(f"{label}: invalid ELF magic {bytes(data[:4])!r}")
    if data[4] != ELFCLASS64:
        raise ValueError(f"{label}: expected 64-bit ELF (EI_CLASS=2, got {data[4]})")
    if data[5] != ELFDATA2LSB:
        raise ValueError(f"{label}: expected little-endian ELF (EI_DATA=1, got {data[5]})")
    e_machine = struct.unpack_from("<H", data, 18)[0]
    if e_machine != EM_X86_64:
        raise ValueError(f"{label}: expected x86_64 ELF (e_machine=62, got {e_machine})")


def _download_asset(url, token="", max_bytes=MAX_DOWNLOAD_BYTES, attempts=4):
    if not url.startswith("https://github.com/"):
        raise ValueError(f"Refusing non-GitHub HTTPS asset URL: {url}")
    # Public GitHub release asset downloads redirect to signed CDN URLs; never
    # send GITHUB_TOKEN on /releases/download/ requests (and strip across hosts).
    headers = {
        "Accept": "application/octet-stream",
        "Accept-Encoding": "gzip",
        "User-Agent": "ps5-nano-store-update-bot",
    }
    if token and url.startswith("https://api.github.com/"):
        headers["Authorization"] = f"Bearer {token}"

    last_err = None
    for attempt in range(attempts):
        req = urllib.request.Request(url, headers=headers)
        chunks = []
        total_wire = 0
        total_out = 0
        try:
            with _HTTPS_OPENER.open(req, timeout=120) as resp:
                is_gzip = resp.headers.get("Content-Encoding", "").strip().lower() == "gzip"
                decomp = zlib.decompressobj(16 + zlib.MAX_WBITS) if is_gzip else None
                while True:
                    chunk = resp.read(1 << 16)
                    if not chunk:
                        break
                    total_wire += len(chunk)
                    if total_wire > max_bytes:
                        raise ValueError(f"Asset exceeds {max_bytes} bytes limit")
                    if decomp is not None:
                        out = decomp.decompress(chunk, max_bytes - total_out + 1)
                        total_out += len(out)
                        if total_out > max_bytes or decomp.unconsumed_tail:
                            raise ValueError(f"Decompressed asset exceeds {max_bytes} bytes limit")
                        chunks.append(out)
                    else:
                        chunks.append(chunk)
                if decomp is not None:
                    tail = decomp.flush(max_bytes - total_out + 1)
                    total_out += len(tail)
                    if total_out > max_bytes:
                        raise ValueError(f"Decompressed asset exceeds {max_bytes} bytes limit")
                    chunks.append(tail)
            return b"".join(chunks)
        except ValueError:
            raise
        except (urllib.error.URLError, TimeoutError, OSError, zlib.error) as exc:
            last_err = exc
            if attempt + 1 < attempts:
                time.sleep(1 + attempt)
    raise last_err


def inspect_downloaded_homebrew_zip(raw_bytes, asset_name, title_id, zip_root="", expected_digest=""):
    """Verify a native PS5 homebrew .zip package before pinning it in profiles/*.json."""
    if not asset_name.lower().endswith(".zip"):
        raise ValueError(f"{asset_name}: expected a .zip homebrew archive")
    if len(raw_bytes) == 0 or len(raw_bytes) > MAX_HOMEBREW_ZIP_BYTES:
        raise ValueError(f"{asset_name}: invalid archive size ({len(raw_bytes)} bytes)")
    raw_sha = sha256_bytes(raw_bytes)
    if expected_digest and raw_sha != expected_digest.lower():
        raise ValueError(
            f"{asset_name}: downloaded SHA-256 ({raw_sha}) does not match GitHub digest ({expected_digest})"
        )

    prefix = f"{zip_root}/" if zip_root else ""
    found_eboot = False
    found_param = False

    with tempfile.TemporaryFile() as tf:
        tf.write(raw_bytes)
        tf.seek(0)
        with zipfile.ZipFile(tf, "r") as zf:
            infos = zf.infolist()
            if not infos or len(infos) > 4096:
                raise ValueError(f"{asset_name}: unexpected entry count ({len(infos)})")
            total_uncomp = 0
            for info in infos:
                name = info.filename
                if not name or name.startswith("/") or "\\" in name or "//" in name:
                    raise ValueError(f"{asset_name}: unsafe archive entry path {name!r}")
                if len(name) >= 384:
                    raise ValueError(f"{asset_name}: archive entry path too long ({len(name)} bytes)")
                if any(ord(ch) < 0x20 for ch in name):
                    raise ValueError(f"{asset_name}: control character in archive entry path {name!r}")
                trimmed = name[:-1] if name.endswith("/") else name
                parts = trimmed.split("/") if trimmed else []
                if len(parts) > 16:
                    raise ValueError(f"{asset_name}: archive entry nesting exceeds 16 levels: {name!r}")
                if any(seg in ("", ".", "..") for seg in parts):
                    raise ValueError(f"{asset_name}: traversal archive entry path {name!r}")
                if info.flag_bits & 0x1:
                    raise ValueError(f"{asset_name}: encrypted zip entry {name!r} is not supported")
                if (
                    info.file_size >= 0xFFFFFFFF
                    or info.compress_size >= 0xFFFFFFFF
                    or info.header_offset >= 0xFFFFFFFF
                ):
                    raise ValueError(f"{asset_name}: ZIP64 entry {name!r} is not supported")
                unix_mode = (info.external_attr >> 16) & 0o170000
                if unix_mode == 0o120000:
                    raise ValueError(f"{asset_name}: archive contains symlink {name!r}")
                if unix_mode not in (0, 0o100000, 0o040000):
                    raise ValueError(f"{asset_name}: archive contains disallowed special file {name!r}")
                if unix_mode == 0o040000 and not info.is_dir():
                    raise ValueError(f"{asset_name}: directory entry {name!r} missing trailing slash")
                if info.compress_type not in (zipfile.ZIP_STORED, zipfile.ZIP_DEFLATED):
                    raise ValueError(
                        f"{asset_name}: unsupported zip compression method {info.compress_type} for {name!r}"
                    )
                if info.compress_type == zipfile.ZIP_STORED and info.compress_size != info.file_size:
                    raise ValueError(f"{asset_name}: stored size mismatch for {name!r}")
                if prefix and name != prefix and not name.startswith(prefix):
                    raise ValueError(f"{asset_name}: entry {name!r} outside expected zip_root {prefix!r}")
                rel = name[len(prefix):] if prefix else name
                if not info.is_dir():
                    if info.file_size > MAX_ZIP_ENTRY_UNCOMP or info.compress_size > MAX_ZIP_ENTRY_UNCOMP + 65536:
                        raise ValueError(f"{asset_name}: entry {name!r} exceeds 128 MiB limit")
                    # Stream-decompress every entry to verify CRC-32 and real
                    # uncompressed size (matching store/zip_extract.c).
                    entry_limit = min(MAX_ZIP_ENTRY_UNCOMP, MAX_ZIP_TOTAL_UNCOMP - total_uncomp)
                    if rel == "sce_sys/param.json":
                        param_bytes = _read_zip_member_limited(
                            zf, info, min(entry_limit, 1024 * 1024), asset_name
                        )
                        total_uncomp += len(param_bytes)
                        param_raw = param_bytes.decode("utf-8", errors="strict")
                        param_doc = json.loads(param_raw)
                        param_tid = str(param_doc.get("titleId") or "")
                        if param_tid != title_id:
                            raise ValueError(
                                f"{asset_name}: param.json titleId {param_tid!r} does not match expected {title_id!r}"
                            )
                        found_param = True
                    else:
                        entry_size = 0
                        with zf.open(info, "r") as stream:
                            while True:
                                buf = stream.read(1 << 16)
                                if not buf:
                                    break
                                entry_size += len(buf)
                                if entry_size > entry_limit:
                                    raise ValueError(
                                        f"{asset_name}: decompressed entry {name!r} exceeds size safety cap"
                                    )
                        total_uncomp += entry_size
                        if rel == "eboot.bin":
                            found_eboot = True

    if not found_eboot or not found_param:
        raise ValueError(
            f"{asset_name}: missing required PS5 homebrew files (eboot.bin={found_eboot}, sce_sys/param.json={found_param})"
        )

    return {
        "sha256": raw_sha,
        "asset_sha256": "",
        "size": len(raw_bytes),
        "is_zip": True,
        "kind": "homebrew_zip",
    }


def apply_package_update_to_json(profile_path, latest_tag, latest_asset, inspected):
    """Update the package block inside a homebrew_zip profiles/<id>.json cleanly in place."""
    with open(profile_path, "r", encoding="utf-8") as f:
        data = json.load(f)

    pkg = data.get("package")
    if not isinstance(pkg, dict):
        raise ValueError(f"{profile_path}: missing package block")

    pkg["tag"] = latest_tag
    pkg["asset"] = latest_asset
    pkg["sha256"] = inspected["sha256"]
    pkg["size"] = int(inspected["size"])

    _write_text_atomic(profile_path, json.dumps(data, indent=2, ensure_ascii=False) + "\n")


def inspect_downloaded_asset(raw_bytes, asset_name, archive_member="", expected_digest=""):
    """Verify downloaded asset bytes and return dict with sha256 (+ asset_sha256 for zips)."""
    raw_sha = sha256_bytes(raw_bytes)
    if expected_digest and raw_sha != expected_digest.lower():
        raise ValueError(
            f"{asset_name}: downloaded SHA-256 ({raw_sha}) does not match GitHub digest ({expected_digest})"
        )

    is_zip = asset_name.lower().endswith(".zip")
    if is_zip:
        if not archive_member:
            raise ValueError(f"{asset_name}: .zip asset requires archive_member")
        with tempfile.TemporaryFile() as tf:
            tf.write(raw_bytes)
            tf.seek(0)
            with zipfile.ZipFile(tf, "r") as zf:
                try:
                    info = zf.getinfo(archive_member)
                except KeyError as exc:
                    raise ValueError(
                        f"{asset_name}: archive_member {archive_member!r} not found in zip"
                    ) from exc
                if info.is_dir() or (info.flag_bits & 0x1):
                    raise ValueError(f"{asset_name}: invalid archive member {archive_member!r}")
                if info.file_size > MAX_DOWNLOAD_BYTES:
                    raise ValueError(f"{asset_name}: archive member exceeds 32 MiB limit")
                elf_bytes = _read_zip_member_limited(zf, info, MAX_DOWNLOAD_BYTES, asset_name)
        validate_ps5_elf(elf_bytes, label=f"{asset_name}:{archive_member}")
        return {
            "sha256": sha256_bytes(elf_bytes),
            "asset_sha256": raw_sha,
            "elf_size": len(elf_bytes),
            "is_zip": True,
        }

    validate_ps5_elf(raw_bytes, label=asset_name)
    return {
        "sha256": raw_sha,
        "asset_sha256": "",
        "elf_size": len(raw_bytes),
        "is_zip": False,
    }


def apply_payload_update_to_json(profile_path, payload_name, latest_tag, latest_asset, inspected):
    """Update one payload block inside profiles/<id>.json cleanly in place."""
    with open(profile_path, "r", encoding="utf-8") as f:
        data = json.load(f)

    if "payload" in data and isinstance(data["payload"], dict):
        targets = [data["payload"]]
    elif "payloads" in data and isinstance(data["payloads"], list):
        targets = [p for p in data["payloads"] if p.get("name") == payload_name]
    else:
        raise ValueError(f"{profile_path}: missing payload block")

    if len(targets) != 1:
        raise ValueError(f"{profile_path}: expected 1 matching payload {payload_name!r}, found {len(targets)}")

    target = targets[0]
    target["tag"] = latest_tag
    target["asset"] = latest_asset
    target["sha256"] = inspected["sha256"]
    if inspected["is_zip"]:
        target["asset_sha256"] = inspected["asset_sha256"]
    else:
        target.pop("asset_sha256", None)
        target.pop("archive_member", None)

    _write_text_atomic(profile_path, json.dumps(data, indent=2, ensure_ascii=False) + "\n")


def update_readme_version(readme_path, repo, old_tag, new_tag):
    """Update the inline version tag next to a repo link in README.md if present."""
    if not os.path.isfile(readme_path) or not repo or not old_tag or old_tag == new_tag:
        return False
    with open(readme_path, "r", encoding="utf-8") as f:
        text = f.read()

    pattern = re.compile(
        r'(href="https://github\.com/' + re.escape(repo) + r'"[^>]*>[^<]*</a>[^<\n]*<code>)'
        + re.escape(old_tag)
        + r"(</code>)"
    )
    updated, count = pattern.subn(lambda m: m.group(1) + new_tag + m.group(2), text)
    if count > 0 and updated != text:
        _write_text_atomic(readme_path, updated)
        return True
    return False


def format_pr_summary(applied, skipped_errors, up_to_date_count):
    lines = [
        "## Automated Upstream App Updates",
        "",
        "Detected newer upstream GitHub releases for pinned Nano Store catalog profiles. "
        "Each release asset was downloaded, verified (64-bit x86_64 ELF or PS5 homebrew ZIP), and pinned by SHA-256.",
        "",
    ]

    if applied:
        lines.extend([
            "| Profile | App | Upstream | Version | SHA-256 |",
            "|---|---|---|---|---|",
        ])
        for item in applied:
            repo_link = f"[{item['repo']}](https://github.com/{item['repo']})"
            ver_link = (
                f"`{item['old_tag']}` &rarr; [{item['new_tag']}]({item['release_url']})"
                if item.get("release_url")
                else f"`{item['old_tag']}` &rarr; `{item['new_tag']}`"
            )
            lines.append(
                f"| `{item['profile']}` | {item['app_name']} | {repo_link} | {ver_link} | `{item['sha256'][:16]}...` |"
            )
        lines.extend([
            "",
            "> Merging this PR into `main` automatically triggers **Update App Catalog** (`.github/workflows/catalog.yml`) "
            "to rebuild and publish **only** the updated app(s) in the rolling `catalog` release.",
        ])
    else:
        lines.append("All checked utility profiles are already up to date.")

    if skipped_errors:
        lines.extend([
            "",
            "### Skipped / Verification Warnings",
            "",
        ])
        for err in skipped_errors:
            lines.append(f"- `{err['profile']}` ({err['repo']}): {err['error']}")

    lines.extend([
        "",
        f"<sub>Checked {len(applied) + len(skipped_errors) + up_to_date_count} pinned GitHub payload(s): "
        f"{len(applied)} updated, {up_to_date_count} up to date, {len(skipped_errors)} skipped.</sub>",
    ])
    return "\n".join(lines) + "\n"


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Verify and apply upstream GitHub release updates to profiles/*.json."
    )
    parser.add_argument("--profile", default="", help="Only update a specific profile ID.")
    parser.add_argument("--dry-run", action="store_true", help="Check and verify without writing files.")
    parser.add_argument(
        "--include-prereleases",
        action="store_true",
        help="Also consider GitHub prereleases for stable profiles.",
    )
    parser.add_argument("--readme", default=os.path.join(ROOT, "README.md"), help="Path to README.md.")
    parser.add_argument("--summary-out", default="", help="Write Markdown PR summary to path.")
    parser.add_argument("--json-out", default="", help="Write JSON report to path.")
    args = parser.parse_args(argv)

    token = os.environ.get("GITHUB_TOKEN") or os.environ.get("GH_TOKEN") or ""
    profiles = validate_all_profiles()
    if args.profile:
        profiles = [p for p in profiles if p["id"] == args.profile]
        if not profiles:
            raise SystemExit(f"Error: unknown profile {args.profile!r}")

    release_cache = {}
    applied = []
    skipped_errors = []
    up_to_date = 0

    for profile in profiles:
        if profile["id"] == "nano-store":
            continue
        is_homebrew_zip = profile.get("kind") == "homebrew_zip"
        sources = list(check_updates.iter_github_sources(profile))
        for payload in sources:
            repo = payload["repo"]
            label = (
                f"{profile['id']}/{payload['name']}"
                if not is_homebrew_zip and len(profile["payloads"]) > 1
                else profile["id"]
            )
            try:
                if repo not in release_cache:
                    release_cache[repo] = check_updates._fetch_releases(repo, token=token)
                res = check_updates.compare_profile_release(
                    profile,
                    release_cache[repo],
                    payload=payload,
                    include_prereleases=args.include_prereleases,
                )
            except (urllib.error.URLError, TimeoutError, json.JSONDecodeError) as exc:
                skipped_errors.append({"profile": label, "repo": repo, "error": str(exc)})
                continue

            if not res["update_available"]:
                if res["status"] == "up-to-date":
                    up_to_date += 1
                else:
                    skipped_errors.append({"profile": label, "repo": repo, "error": res["status"]})
                continue

            try:
                max_bytes = MAX_HOMEBREW_ZIP_BYTES if is_homebrew_zip else MAX_DOWNLOAD_BYTES
                raw_bytes = _download_asset(res["download_url"], token=token, max_bytes=max_bytes)
                if is_homebrew_zip:
                    inspected = inspect_downloaded_homebrew_zip(
                        raw_bytes,
                        asset_name=res["latest_asset"],
                        title_id=profile["title_id"],
                        zip_root=payload.get("zip_root", ""),
                        expected_digest=res["latest_sha256"],
                    )
                else:
                    inspected = inspect_downloaded_asset(
                        raw_bytes,
                        asset_name=res["latest_asset"],
                        archive_member=str(payload.get("archive_member") or ""),
                        expected_digest=res["latest_sha256"],
                    )
                if inspected["sha256"].lower() == payload["sha256"].lower():
                    up_to_date += 1
                    continue

                if not args.dry_run:
                    if is_homebrew_zip:
                        apply_package_update_to_json(
                            profile["source_path"],
                            latest_tag=res["latest_tag"],
                            latest_asset=res["latest_asset"],
                            inspected=inspected,
                        )
                    else:
                        apply_payload_update_to_json(
                            profile["source_path"],
                            payload_name=payload["name"],
                            latest_tag=res["latest_tag"],
                            latest_asset=res["latest_asset"],
                            inspected=inspected,
                        )
                    update_readme_version(
                        args.readme,
                        repo=repo,
                        old_tag=payload["tag"],
                        new_tag=res["latest_tag"],
                    )

                applied.append({
                    "profile": label,
                    "profile_id": profile["id"],
                    "app_name": profile["app_name"],
                    "repo": repo,
                    "old_tag": payload["tag"],
                    "new_tag": res["latest_tag"],
                    "old_asset": payload["asset"],
                    "new_asset": res["latest_asset"],
                    "sha256": inspected["sha256"],
                    "asset_sha256": inspected.get("asset_sha256", ""),
                    "elf_size": inspected.get("elf_size", inspected.get("size", 0)),
                    "release_url": res["release_url"],
                })
            except (urllib.error.URLError, TimeoutError, ValueError, zipfile.BadZipFile, zlib.error, OSError, json.JSONDecodeError) as exc:
                skipped_errors.append({"profile": label, "repo": repo, "error": str(exc)})

    if applied and not args.dry_run:
        validate_all_profiles()

    summary_md = format_pr_summary(applied, skipped_errors, up_to_date)
    if args.summary_out:
        with open(args.summary_out, "w", encoding="utf-8") as f:
            f.write(summary_md)

    report = {
        "applied": applied,
        "skipped": skipped_errors,
        "up_to_date": up_to_date,
    }
    if args.json_out:
        with open(args.json_out, "w", encoding="utf-8") as f:
            json.dump(report, f, indent=2)
            f.write("\n")

    if applied:
        for item in applied:
            mode = "[dry-run] " if args.dry_run else ""
            print(
                f"{mode}Updated {item['profile']} ({item['old_tag']} -> {item['new_tag']}, "
                f"sha256={item['sha256'][:16]}...)"
            )
    else:
        print(f"No profile updates applied ({up_to_date} up to date, {len(skipped_errors)} skipped).")

    if skipped_errors:
        for err in skipped_errors:
            print(f"Warning: skipped {err['profile']} ({err['repo']}): {err['error']}", file=sys.stderr)

    return 0


if __name__ == "__main__":
    sys.exit(main())

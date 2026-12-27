#!/usr/bin/env python3
"""Load, validate, and export build profiles for independent PS5 shortcuts.

Each profile in profiles/<id>.json defines a self-contained homescreen app:
unique PS5 Title ID, unique loopback port (so its HTML5 AppCache does not
overwrite other shortcuts), display name, icon, and one or more embedded ELF
payloads (`payload` for single-payload shortcuts or `payloads` for sequential
combo shortcuts).

Profiles may optionally declare `"variant_of": "<base_id>"` to share the exact
PS5 homescreen identity (`title_id`, `port`, `thread_name`) of a base profile
as mutually exclusive install choices (e.g. `kstuff-ng` vs `kstuff-ng` combos).

Usage:
    profile_config.py --sync-header          # write include/wkali_profile.h if changed
    profile_config.py --write-mk <path>      # write Make variable assignments if changed
    profile_config.py --get <field>          # print one resolved field
    profile_config.py --shell                # emit POSIX shell assignments
    profile_config.py --json                 # print full resolved profile JSON
    profile_config.py --validate-all         # validate all profiles/*.json
    profile_config.py --list                 # list available profile IDs
"""

import argparse
import glob
import json
import os
import re
import shlex
import struct
import sys
import tempfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PROFILES_DIR = os.path.join(REPO, "profiles")
PROFILE_HEADER = os.path.join(REPO, "include", "wkali_profile.h")
DEFAULT_PROFILE = "nano-store"
MAX_COMBO_PAYLOADS = 8
MAX_SUPPRESS_APP_IDS = 4
MAX_HOMEBREW_ZIP_SIZE = 256 * 1024 * 1024
HOMEBREW_ROOT = "/data/homebrew"
VALID_KINDS = ("shortcut", "homebrew_zip")
VALID_PLACEMENTS = ("media", "games")

# Reserved identities that checked-in ps5-nano-store profiles must never collide with:
# - itsPLK/ps5-webkit-autoloader: WKAL00001 on 127.0.0.1:18181
# - itsPLK/ps5-webkit-remote-loader: WKRL00001 on 127.0.0.1:18180
# - victorgmbraga/ps5-nano-jb: WKKS00001 on 127.0.0.1:18182
RESERVED_UPSTREAM_TITLE_IDS = {
    "WKAL00001": "upstream ps5-webkit-autoloader",
    "WKRL00001": "ps5-webkit-remote-loader",
    "WKKS00001": "PS5 Nano JB (victorgmbraga/ps5-nano-jb)",
}
RESERVED_UPSTREAM_PORTS = {
    18181: "upstream ps5-webkit-autoloader",
    18180: "ps5-webkit-remote-loader",
    18182: "PS5 Nano JB (victorgmbraga/ps5-nano-jb)",
    18199: "PS5 Nano Store HTTP server",
}

RE_ID = re.compile(r"^[a-z0-9][a-z0-9_-]{0,31}$")
RE_TITLE_ID = re.compile(r"^[A-Z0-9]{9}$")
RE_THREAD_NAME = re.compile(r"^[A-Za-z0-9._-]{1,15}$")
RE_ELF_PREFIX = re.compile(r"^[A-Za-z0-9._-]{1,64}$")
RE_PROCESS_NAME = re.compile(r"^[A-Za-z0-9._-]{1,19}$")
RE_REPO = re.compile(r"^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$")
RE_SHA256 = re.compile(r"^[0-9a-fA-F]{64}$")
RE_CONTROL = re.compile(r"[\x00-\x1f\x7f]")


class ProfileError(ValueError):
    """Raised when a profile definition or override is invalid."""


def _parse_bool(value, field_name):
    if isinstance(value, bool):
        return value
    if isinstance(value, str):
        low = value.strip().lower()
        if low in ("1", "true", "yes", "on"):
            return True
        if low in ("0", "false", "no", "off"):
            return False
    raise ProfileError(f"Invalid boolean for {field_name}: {value!r}")


def _parse_optional_int(raw_val, env_val, field_name, min_val, max_val):
    if env_val is not None:
        s = env_val.strip()
        if s == "" or s == "0" or s.lower() in ("none", "default"):
            return None
        val = s
    else:
        val = raw_val
        if val is None or val == "":
            return None
    if isinstance(val, bool):
        raise ProfileError(f"Invalid integer for {field_name}: {val!r}")
    try:
        parsed = int(val)
    except (TypeError, ValueError) as exc:
        raise ProfileError(f"Invalid integer for {field_name}: {val!r}") from exc
    if not (min_val <= parsed <= max_val):
        raise ProfileError(
            f"{field_name} out of range ({parsed}; expected {min_val}..{max_val})"
        )
    return parsed


def _parse_nonneg_int(raw_val, default_val, field_name, max_val=30000):
    if raw_val is None or raw_val == "":
        return default_val
    if isinstance(raw_val, bool):
        raise ProfileError(f"Invalid integer for {field_name}: {raw_val!r}")
    try:
        parsed = int(raw_val)
    except (TypeError, ValueError) as exc:
        raise ProfileError(f"Invalid integer for {field_name}: {raw_val!r}") from exc
    if not (0 <= parsed <= max_val):
        raise ProfileError(
            f"{field_name} out of range ({parsed}; expected 0..{max_val})"
        )
    return parsed


PNG_MAGIC = b"\x89PNG\r\n\x1a\n"
PNG_COLOR_TYPES_ALLOWED = {2: "RGB", 6: "RGBA"}


def validate_png_icon(icon_path):
    """Verify a PNG icon meets PS5 homescreen icon0.png requirements:
    512x512, 8-bit/channel RGB or RGBA, non-interlaced.
    """
    try:
        with open(icon_path, "rb") as f:
            header = f.read(29)
    except OSError as exc:
        raise ProfileError(f"Unable to read PNG icon {icon_path}: {exc}") from exc

    if len(header) < 29 or header[:8] != PNG_MAGIC:
        raise ProfileError(f"Icon {icon_path} is not a valid PNG file")

    ihdr_len, chunk_type = struct.unpack(">I4s", header[8:16])
    if chunk_type != b"IHDR" or ihdr_len != 13:
        raise ProfileError(f"Icon {icon_path} has an invalid PNG IHDR chunk")

    width, height, bit_depth, color_type, _comp, _filt, interlace = struct.unpack(
        ">IIBBBBB", header[16:29]
    )
    if (width, height) != (512, 512):
        raise ProfileError(
            f"PNG icon {icon_path} must be 512x512 (got {width}x{height})"
        )
    if bit_depth != 8 or color_type not in PNG_COLOR_TYPES_ALLOWED:
        raise ProfileError(
            f"PNG icon {icon_path} must be 8-bit RGB or RGBA "
            f"(got bit_depth={bit_depth}, color_type={color_type})"
        )
    if interlace != 0:
        raise ProfileError(
            f"PNG icon {icon_path} must be non-interlaced (got interlace={interlace})"
        )


def _check_display_text(value, field_name, max_len=48):
    if not isinstance(value, str):
        raise ProfileError(f"{field_name} must be a string")
    value = value.strip()
    if not value or len(value) > max_len:
        raise ProfileError(f"{field_name} must be 1..{max_len} characters")
    if RE_CONTROL.search(value):
        raise ProfileError(f"{field_name} must not contain control characters")
    return value


def resolve_profile_path(profile_spec=None, env=None):
    """Resolve a profile name or JSON path to an existing file path."""
    env = os.environ if env is None else env
    spec = (profile_spec if profile_spec is not None else env.get("PROFILE", "")).strip()
    if not spec:
        spec = DEFAULT_PROFILE

    candidates = []
    if spec.endswith(".json") or os.sep in spec or "/" in spec:
        if os.path.isabs(spec):
            candidates.append(spec)
        else:
            candidates.append(os.path.join(REPO, spec))
            candidates.append(os.path.abspath(spec))
    else:
        candidates.append(os.path.join(PROFILES_DIR, f"{spec}.json"))

    for path in candidates:
        if os.path.isfile(path):
            return os.path.abspath(path)

    available = sorted(
        os.path.splitext(os.path.basename(p))[0]
        for p in glob.glob(os.path.join(PROFILES_DIR, "*.json"))
    )
    hint = f" Available profiles: {', '.join(available)}." if available else ""
    raise ProfileError(f"Profile not found: {spec!r}.{hint}")


def _resolve_repo_path(path, base_dir):
    if os.path.isabs(path):
        return path
    repo_candidate = os.path.join(REPO, path)
    if os.path.exists(repo_candidate) or os.path.abspath(base_dir) == os.path.abspath(PROFILES_DIR):
        return os.path.abspath(repo_candidate)
    return os.path.abspath(os.path.join(base_dir, path))


def _normalize_payload(raw_payload, idx, profile_id, app_name, deps_dir, base_dir, env, is_primary, used_dests):
    if not isinstance(raw_payload, dict):
        raise ProfileError(f"Profile {profile_id!r} payload[{idx}] must be a JSON object")

    label = "payload" if is_primary else f"payloads[{idx}]"

    payload_name = _check_display_text(
        (env.get("PAYLOAD_NAME") if is_primary else None)
        or raw_payload.get("name")
        or (app_name if is_primary else ""),
        f"{label}.name",
    )
    process_name = str(
        (env.get("PAYLOAD_PROCESS_NAME") if is_primary else None)
        or raw_payload.get("process_name", "")
    ).strip()
    if not RE_PROCESS_NAME.match(process_name):
        raise ProfileError(
            f"Invalid {label}.process_name {process_name!r}; expected 1..19 chars matching {RE_PROCESS_NAME.pattern}"
        )

    dedup_raw = (
        env.get("PAYLOAD_DEDUP")
        if is_primary and env.get("PAYLOAD_DEDUP") not in (None, "")
        else raw_payload.get("deduplicate", True)
    )
    deduplicate = _parse_bool(dedup_raw, f"{label}.deduplicate")

    default_retry = process_name == "kstuff.elf"
    retry_raw = raw_payload.get("retry_on_early_exit", default_retry)
    retry_on_early_exit = _parse_bool(retry_raw, f"{label}.retry_on_early_exit")

    verify_ms = _parse_nonneg_int(
        raw_payload.get("verify_ms"),
        1500 if retry_on_early_exit else 0,
        f"{label}.verify_ms",
    )
    delay_after_ms = _parse_nonneg_int(
        raw_payload.get("delay_after_ms"),
        0,
        f"{label}.delay_after_ms",
    )
    required = _parse_bool(raw_payload.get("required", True), f"{label}.required")

    # Payload source: local path (PAYLOAD_BIN or payload.path) OR GitHub release (repo + tag).
    local_override = (env.get("PAYLOAD_BIN") or "").strip() if is_primary else ""
    local_profile_path = str(raw_payload.get("path") or "").strip()
    payload_path = local_override or local_profile_path

    default_repo = str(raw_payload.get("repo") or "").strip()
    default_tag = str(raw_payload.get("tag") or "").strip()
    default_asset = str(raw_payload.get("asset") or process_name).strip()
    default_archive_member = str(raw_payload.get("archive_member") or "").strip()
    default_asset_sha256 = str(raw_payload.get("asset_sha256") or "").strip().lower()
    default_sha256 = str(raw_payload.get("sha256") or "").strip().lower()

    payload_repo = str((env.get("PAYLOAD_REPO") if is_primary else None) or default_repo).strip()
    if is_primary and env.get("PAYLOAD_TAG"):
        payload_tag = env["PAYLOAD_TAG"].strip()
    elif is_primary and profile_id == "kstuff-ng" and env.get("KSTUFF_TAG"):
        payload_tag = env["KSTUFF_TAG"].strip()
    else:
        payload_tag = default_tag

    payload_asset = str((env.get("PAYLOAD_ASSET") if is_primary else None) or default_asset).strip()
    archive_member = default_archive_member

    explicit_sha = None
    if is_primary and "PAYLOAD_SHA256" in env:
        explicit_sha = env["PAYLOAD_SHA256"].strip().lower()
    elif is_primary and profile_id == "kstuff-ng" and "KSTUFF_SHA256" in env:
        explicit_sha = env["KSTUFF_SHA256"].strip().lower()

    source_overridden = (
        not payload_path
        and (payload_repo != default_repo or payload_tag != default_tag or payload_asset != default_asset)
    )
    if explicit_sha is not None:
        payload_sha256 = explicit_sha
    elif local_override or source_overridden:
        payload_sha256 = ""
    else:
        payload_sha256 = default_sha256

    if local_override or source_overridden:
        payload_asset_sha256 = ""
    else:
        payload_asset_sha256 = default_asset_sha256

    if payload_sha256 and not RE_SHA256.match(payload_sha256):
        raise ProfileError(f"Invalid {label} sha256 {payload_sha256!r}; expected 64 hex characters")
    if payload_asset_sha256 and not RE_SHA256.match(payload_asset_sha256):
        raise ProfileError(f"Invalid {label} asset_sha256 {payload_asset_sha256!r}; expected 64 hex characters")

    if payload_path:
        if archive_member:
            raise ProfileError(f"Profile {profile_id!r} {label}.archive_member is only supported for GitHub .zip assets")
        resolved_local = _resolve_repo_path(payload_path, base_dir)
        payload_source = "local"
        payload_dest = resolved_local
        payload_repo = ""
        payload_tag = ""
        payload_asset = os.path.basename(resolved_local)
        payload_asset_sha256 = ""
    else:
        if not payload_repo or not payload_tag:
            raise ProfileError(
                f"Profile {profile_id!r} {label} must define either 'path' or both 'repo' and 'tag'"
            )
        if not RE_REPO.match(payload_repo):
            raise ProfileError(f"Invalid {label}.repo {payload_repo!r}; expected 'owner/repo'")
        if (
            RE_CONTROL.search(payload_tag)
            or any(ch in payload_tag for ch in (" ", "/", "\\", "?", "#"))
            or ".." in payload_tag
        ):
            raise ProfileError(f"Invalid {label}.tag {payload_tag!r}")
        if (
            not payload_asset
            or "/" in payload_asset
            or "\\" in payload_asset
            or ".." in payload_asset
            or payload_asset in (".", "..")
            or RE_CONTROL.search(payload_asset)
        ):
            raise ProfileError(f"Invalid {label}.asset {payload_asset!r}")
        if archive_member:
            if not payload_asset.lower().endswith(".zip"):
                raise ProfileError(
                    f"Profile {profile_id!r} {label}.archive_member requires a .zip asset (got {payload_asset!r})"
                )
            parts = archive_member.split("/")
            if (
                RE_CONTROL.search(archive_member)
                or "\\" in archive_member
                or archive_member.startswith("/")
                or archive_member.endswith("/")
                or any(part in ("", ".", "..") for part in parts)
            ):
                raise ProfileError(f"Invalid {label}.archive_member {archive_member!r}")
        payload_source = "github"
        dest_name = os.path.basename(archive_member) if archive_member else payload_asset
        candidate_dest = os.path.join(deps_dir, dest_name)
        if candidate_dest in used_dests:
            candidate_dest = os.path.join(deps_dir, f"{idx}_{dest_name}")
        payload_dest = candidate_dest

    used_dests.add(payload_dest)
    return {
        "name": payload_name,
        "process_name": process_name,
        "deduplicate": deduplicate,
        "retry_on_early_exit": retry_on_early_exit,
        "verify_ms": verify_ms,
        "delay_after_ms": delay_after_ms,
        "required": required,
        "source": payload_source,
        "repo": payload_repo,
        "tag": payload_tag,
        "asset": payload_asset,
        "archive_member": archive_member,
        "asset_sha256": payload_asset_sha256,
        "sha256": payload_sha256,
        "dest": payload_dest,
    }


def _parse_web_ui(raw_web_ui, appcache_port, profile_id):
    if raw_web_ui is None:
        return None
    if not isinstance(raw_web_ui, dict):
        raise ProfileError(f"Profile {profile_id!r} 'web_ui' must be a JSON object")

    port_raw = raw_web_ui.get("port")
    try:
        if isinstance(port_raw, bool):
            raise ValueError("bool is not a valid port")
        ui_port = int(port_raw)
    except (TypeError, ValueError) as exc:
        raise ProfileError(f"Invalid web_ui.port {port_raw!r}") from exc
    if not (1024 <= ui_port <= 65535):
        raise ProfileError(f"web_ui.port {ui_port} out of range (expected 1024..65535)")
    if ui_port == appcache_port:
        raise ProfileError(
            f"Profile {profile_id!r} web_ui.port ({ui_port}) must differ from AppCache port"
        )

    def _check_path(raw_val, default_val, field_name):
        val = default_val if raw_val is None else raw_val
        if not isinstance(val, str):
            raise ProfileError(f"{field_name} must be a string")
        val = val.strip()
        if not val.startswith("/") or len(val) > 128:
            raise ProfileError(f"{field_name} must start with '/' and be <= 128 chars (got {val!r})")
        if RE_CONTROL.search(val) or any(ch.isspace() for ch in val):
            raise ProfileError(f"{field_name} must not contain whitespace or control characters")
        return val

    path = _check_path(raw_web_ui.get("path"), "/", "web_ui.path")
    probe_path = _check_path(raw_web_ui.get("probe_path"), path, "web_ui.probe_path")
    auto_open = _parse_bool(raw_web_ui.get("auto_open", True), "web_ui.auto_open")
    origin = f"http://127.0.0.1:{ui_port}/"
    return {
        "port": ui_port,
        "path": path,
        "probe_path": probe_path,
        "auto_open": auto_open,
        "origin": origin,
        "url": f"http://127.0.0.1:{ui_port}{path}",
        "probe_url": f"http://127.0.0.1:{ui_port}{probe_path}",
    }


def _parse_suppress_app_ids(raw_ids, own_title_id, profile_id):
    if raw_ids is None:
        return []
    if not isinstance(raw_ids, list) or len(raw_ids) > MAX_SUPPRESS_APP_IDS:
        raise ProfileError(
            f"Profile {profile_id!r} 'suppress_app_ids' must be a list of at most {MAX_SUPPRESS_APP_IDS} Title IDs"
        )
    out = []
    seen = set()
    for item in raw_ids:
        if not isinstance(item, str):
            raise ProfileError(f"Profile {profile_id!r} suppress_app_ids entries must be strings")
        tid = item.strip()
        if not RE_TITLE_ID.match(tid):
            raise ProfileError(
                f"Invalid suppress_app_ids entry {tid!r}; expected 9 uppercase alphanumeric chars"
            )
        if tid == own_title_id:
            raise ProfileError(
                f"Profile {profile_id!r} cannot include its own title_id {tid} in suppress_app_ids"
            )
        if tid in RESERVED_UPSTREAM_TITLE_IDS:
            raise ProfileError(
                f"Profile {profile_id!r} suppress_app_ids cannot target reserved {tid} ({RESERVED_UPSTREAM_TITLE_IDS[tid]})"
            )
        if tid.startswith("NPXS"):
            raise ProfileError(
                f"Profile {profile_id!r} suppress_app_ids cannot target PS5 system title {tid}"
            )
        if tid not in seen:
            seen.add(tid)
            out.append(tid)
    return out


def _normalize_package(raw_pkg, profile_id, app_name, title_id):
    if not isinstance(raw_pkg, dict):
        raise ProfileError(f"Profile {profile_id!r} 'package' must be a JSON object")

    pkg_name = _check_display_text(raw_pkg.get("name") or app_name, "package.name")
    repo = str(raw_pkg.get("repo") or "").strip()
    if not repo or not RE_REPO.match(repo):
        raise ProfileError(f"Invalid package.repo {repo!r}; expected 'owner/repo'")

    tag = str(raw_pkg.get("tag") or "").strip()
    if (
        not tag
        or RE_CONTROL.search(tag)
        or any(ch in tag for ch in (" ", "/", "\\", "?", "#"))
        or ".." in tag
    ):
        raise ProfileError(f"Invalid package.tag {tag!r}")

    asset = str(raw_pkg.get("asset") or "").strip()
    if (
        not asset
        or not asset.lower().endswith(".zip")
        or "/" in asset
        or "\\" in asset
        or ".." in asset
        or RE_CONTROL.search(asset)
    ):
        raise ProfileError(f"Invalid package.asset {asset!r}; expected a .zip filename")

    sha256 = str(raw_pkg.get("sha256") or "").strip().lower()
    if sha256 and not RE_SHA256.match(sha256):
        raise ProfileError(f"Invalid package.sha256 {sha256!r}; expected 64 hex characters")

    size_raw = raw_pkg.get("size")
    if isinstance(size_raw, bool):
        raise ProfileError(f"Invalid package.size {size_raw!r}")
    try:
        size = int(size_raw)
    except (TypeError, ValueError) as exc:
        raise ProfileError(f"Invalid package.size {size_raw!r}") from exc
    if not (1 <= size <= MAX_HOMEBREW_ZIP_SIZE):
        raise ProfileError(
            f"package.size out of range ({size}; expected 1..{MAX_HOMEBREW_ZIP_SIZE})"
        )

    expected_install_dir = f"{HOMEBREW_ROOT}/{title_id}"
    install_dir = str(raw_pkg.get("install_dir") or expected_install_dir).strip()
    if install_dir != expected_install_dir:
        raise ProfileError(
            f"Invalid package.install_dir {install_dir!r}; must be {expected_install_dir!r}"
        )

    zip_root = str(raw_pkg.get("zip_root") if raw_pkg.get("zip_root") is not None else title_id).strip()
    if zip_root:
        if (
            "/" in zip_root
            or "\\" in zip_root
            or zip_root in (".", "..")
            or RE_CONTROL.search(zip_root)
        ):
            raise ProfileError(f"Invalid package.zip_root {zip_root!r}")

    return {
        "name": pkg_name,
        "source": "github",
        "repo": repo,
        "tag": tag,
        "asset": asset,
        "sha256": sha256,
        "size": size,
        "install_dir": install_dir,
        "zip_root": zip_root,
        "url": f"https://github.com/{repo}/releases/download/{tag}/{asset}",
    }


def load_profile(profile_spec=None, env=None):
    """Load, apply env overrides, validate, and normalize a build profile."""
    env = os.environ if env is None else env
    source_path = resolve_profile_path(profile_spec, env=env)
    base_dir = os.path.dirname(source_path)

    try:
        with open(source_path, "r", encoding="utf-8") as f:
            raw = json.load(f)
    except (OSError, json.JSONDecodeError) as exc:
        raise ProfileError(f"Failed to read profile {source_path}: {exc}") from exc

    if not isinstance(raw, dict):
        raise ProfileError(f"Profile {source_path} must be a JSON object")

    kind = str(raw.get("kind") or "shortcut").strip().lower()
    if kind not in VALID_KINDS:
        raise ProfileError(f"Profile {source_path} has unsupported kind {kind!r}; expected one of {VALID_KINDS}")

    profile_id = str(raw.get("id") or os.path.splitext(os.path.basename(source_path))[0]).strip()
    if not RE_ID.match(profile_id):
        raise ProfileError(
            f"Invalid profile id {profile_id!r}; expected lowercase slug matching {RE_ID.pattern}"
        )

    variant_of = str(raw.get("variant_of") or "").strip()
    if variant_of:
        if kind != "shortcut":
            raise ProfileError(f"Profile {profile_id!r} of kind {kind!r} cannot set variant_of")
        if not RE_ID.match(variant_of):
            raise ProfileError(f"Invalid variant_of {variant_of!r}")
        if variant_of == profile_id:
            raise ProfileError(f"Profile {profile_id!r} cannot set variant_of to itself")

    app_name = _check_display_text(env.get("APP_NAME") or raw.get("app_name", ""), "app_name")
    raw_author = raw.get("author")
    explicit_author = (
        _check_display_text(raw_author, "author", max_len=64)
        if raw_author is not None and str(raw_author).strip() != ""
        else ""
    )

    title_id = str(env.get("TITLE_ID") or raw.get("title_id", "")).strip()
    if not RE_TITLE_ID.match(title_id):
        raise ProfileError(f"Invalid title_id {title_id!r}; expected 9 uppercase alphanumeric chars (e.g. WKKS00001)")
    if title_id.startswith("NPXS"):
        raise ProfileError(f"Profile {profile_id!r} cannot use system title_id {title_id}")

    icon_rel = str(env.get("ICON_PATH") or raw.get("icon") or "assets/icon.svg").strip()
    icon_path = _resolve_repo_path(icon_rel, base_dir)
    if not os.path.isfile(icon_path):
        raise ProfileError(f"Icon file not found: {icon_rel!r} (resolved to {icon_path})")
    if icon_path.lower().endswith(".png"):
        validate_png_icon(icon_path)

    raw_summary = raw.get("summary")
    summary = (
        _check_display_text(raw_summary, "summary", max_len=150)
        if raw_summary is not None and str(raw_summary).strip() != ""
        else ""
    )

    if kind == "homebrew_zip":
        if "payload" in raw or "payloads" in raw:
            raise ProfileError(f"Profile {source_path} of kind 'homebrew_zip' must define 'package', not 'payload'/'payloads'")
        if "package" not in raw:
            raise ProfileError(f"Profile {source_path} of kind 'homebrew_zip' must define 'package'")
        if title_id.startswith("NPXS"):
            raise ProfileError(f"Profile {profile_id!r} cannot use system title_id {title_id}")

        placement = str(raw.get("placement") or "games").strip().lower()
        if placement not in VALID_PLACEMENTS:
            raise ProfileError(f"Invalid placement {placement!r}; expected one of {VALID_PLACEMENTS}")

        package = _normalize_package(raw["package"], profile_id, app_name, title_id)
        return {
            "id": profile_id,
            "kind": kind,
            "variant_of": "",
            "source_path": source_path,
            "app_name": app_name,
            "author": _derive_author(explicit_author, [package]),
            "app_version": _derive_app_version(raw, [package]),
            "title_id": title_id,
            "port": 0,
            "thread_name": "",
            "elf_prefix": "",
            "icon_path": icon_path,
            "placement": placement,
            "summary": summary,
            "display_location": None,
            "sort_priority": None,
            "hide_after_launch": False,
            "web_ui": None,
            "suppress_app_ids": [],
            "deps_dir": "",
            "deps_stamp": "",
            "launcher_name": "",
            "launcher_bin": "",
            "launcher_work": "",
            "payload": None,
            "payloads": [],
            "package": package,
        }

    has_single = "payload" in raw
    has_multi = "payloads" in raw
    if has_single and has_multi:
        raise ProfileError(f"Profile {source_path} must define either 'payload' or 'payloads', not both")
    if has_multi:
        raw_payloads = raw.get("payloads")
        if not isinstance(raw_payloads, list) or not (1 <= len(raw_payloads) <= MAX_COMBO_PAYLOADS):
            raise ProfileError(
                f"Profile {source_path} 'payloads' must be a list of 1..{MAX_COMBO_PAYLOADS} objects"
            )
    elif has_single:
        if not isinstance(raw.get("payload"), dict):
            raise ProfileError(f"Profile {source_path} 'payload' must be a JSON object")
        raw_payloads = [raw["payload"]]
    else:
        raise ProfileError(f"Profile {source_path} must contain 'payload' or 'payloads'")

    port_raw = env.get("WKALI_PORT") if env.get("WKALI_PORT") not in (None, "") else raw.get("port")
    try:
        if isinstance(port_raw, bool):
            raise ValueError("bool is not a valid port")
        port = int(port_raw)
    except (TypeError, ValueError) as exc:
        raise ProfileError(f"Invalid port {port_raw!r}") from exc
    if not (1024 <= port <= 65535):
        raise ProfileError(f"Port {port} out of range (expected 1024..65535)")

    thread_name = str(env.get("THREAD_NAME") or raw.get("thread_name", "")).strip()
    if not RE_THREAD_NAME.match(thread_name):
        raise ProfileError(
            f"Invalid thread_name {thread_name!r}; expected 1..15 chars matching {RE_THREAD_NAME.pattern}"
        )

    elf_prefix = str(
        env.get("ELF_PREFIX") or raw.get("elf_prefix") or f"nano-store-{profile_id}"
    ).strip()
    if not RE_ELF_PREFIX.match(elf_prefix):
        raise ProfileError(f"Invalid elf_prefix {elf_prefix!r}")

    display_location = _parse_optional_int(
        raw.get("display_location"),
        env.get("DISPLAY_LOCATION"),
        "display_location",
        1,
        65535,
    )
    sort_priority = _parse_optional_int(
        raw.get("sort_priority"),
        env.get("SORT_PRIORITY"),
        "sort_priority",
        1,
        999,
    )

    hide_raw = (
        env.get("HIDE_AFTER_LAUNCH")
        if env.get("HIDE_AFTER_LAUNCH") not in (None, "")
        else raw.get("hide_after_launch", False)
    )
    hide_after_launch = _parse_bool(hide_raw, "hide_after_launch")

    web_ui = _parse_web_ui(raw.get("web_ui"), port, profile_id)
    suppress_app_ids = _parse_suppress_app_ids(raw.get("suppress_app_ids"), title_id, profile_id)

    deps_dir = os.path.join(REPO, "build", "deps", profile_id)
    launcher_name = f"{profile_id}-launcher.elf"
    launcher_bin = os.path.join(deps_dir, launcher_name)
    launcher_work = os.path.join(REPO, "build", "launcher", profile_id)
    deps_stamp = os.path.join(deps_dir, ".deps.stamp")

    payloads = []
    seen_procs = set()
    used_dests = set()
    for idx, item in enumerate(raw_payloads):
        norm = _normalize_payload(
            item,
            idx=idx,
            profile_id=profile_id,
            app_name=app_name,
            deps_dir=deps_dir,
            base_dir=base_dir,
            env=env,
            is_primary=(idx == 0),
            used_dests=used_dests,
        )
        if norm["process_name"] in seen_procs:
            raise ProfileError(
                f"Profile {profile_id!r} has duplicate payload process_name {norm['process_name']!r}"
            )
        seen_procs.add(norm["process_name"])
        payloads.append(norm)

    return {
        "id": profile_id,
        "kind": kind,
        "variant_of": variant_of,
        "source_path": source_path,
        "app_name": app_name,
        "author": _derive_author(explicit_author, payloads),
        "app_version": _derive_app_version(raw, payloads),
        "title_id": title_id,
        "port": port,
        "thread_name": thread_name,
        "elf_prefix": elf_prefix,
        "icon_path": icon_path,
        "placement": "games" if display_location == 138 else "media",
        "summary": summary,
        "display_location": display_location,
        "sort_priority": sort_priority,
        "hide_after_launch": hide_after_launch,
        "web_ui": web_ui,
        "suppress_app_ids": suppress_app_ids,
        "deps_dir": deps_dir,
        "deps_stamp": deps_stamp,
        "launcher_name": launcher_name,
        "launcher_bin": launcher_bin,
        "launcher_work": launcher_work,
        "payload": payloads[0],
        "payloads": payloads,
        "package": None,
    }


KNOWN_REPO_AUTHORS = {
    "ps5-payload-dev": "John Törnblom",
}


def _derive_author(explicit_author, payloads):
    """Return the developer credit for a profile from an explicit 'author'
    field or derived from the primary upstream GitHub repository owner."""
    if explicit_author:
        return explicit_author
    if payloads:
        repo = str(payloads[0].get("repo") or "").strip()
        if "/" in repo:
            owner = repo.split("/", 1)[0].strip()
            return KNOWN_REPO_AUTHORS.get(owner, owner)
    return ""


def _derive_app_version(raw, payloads):
    """Return a clean per-app version string (without leading 'v') derived from
    an explicit profile 'app_version' or the primary GitHub payload's tag."""
    explicit = str(raw.get("app_version") or "").strip()
    candidate = explicit or (str(payloads[0].get("tag") or "").strip() if payloads else "")
    if not candidate:
        return ""
    if len(candidate) > 1 and candidate[0] in ("v", "V") and candidate[1].isdigit():
        candidate = candidate[1:]
    cleaned = re.sub(r"[^A-Za-z0-9._-]", "-", candidate).strip(".-")
    return cleaned[:40]


def c_string(value):
    escaped = value.replace("\\", "\\\\").replace('"', '\\"')
    return f'"{escaped}"'


def header_text(profile):
    if profile.get("kind") != "shortcut":
        raise ProfileError(
            f"Profile {profile['id']!r} is a {profile.get('kind')!r} package installed directly by Nano Store; "
            "it does not build a WebKit shortcut ELF"
        )
    payload = profile["payload"]
    web_ui = profile.get("web_ui")
    suppress_csv = ",".join(profile.get("suppress_app_ids") or [])
    return (
        "#pragma once\n"
        "/* Auto-generated by tools/profile_config.py - do not edit. */\n"
        "\n"
        f'#define WKAL_PROFILE_ID {c_string(profile["id"])}\n'
        f'#define WKAL_APP_NAME {c_string(profile["app_name"])}\n'
        f'#define WKAL_TITLE_ID {c_string(profile["title_id"])}\n'
        f'#define WKALI_PORT {profile["port"]}\n'
        f'#define WKALI_THREAD_NAME {c_string(profile["thread_name"])}\n'
        f'#define WKAL_PAYLOAD_NAME {c_string(payload["name"])}\n'
        f'#define WKAL_PAYLOAD_PROCESS_NAME {c_string(payload["process_name"])}\n'
        f'#define WKAL_PAYLOAD_DEDUP {1 if payload["deduplicate"] else 0}\n'
        f'#define WKAL_PAYLOAD_COUNT {len(profile["payloads"])}\n'
        f'#define WKAL_DISPLAY_LOCATION {profile["display_location"] or 0}\n'
        f'#define WKAL_SORT_PRIORITY {profile["sort_priority"] or 0}\n'
        f'#define WKAL_HIDE_AFTER_LAUNCH {1 if profile["hide_after_launch"] else 0}\n'
        f'#define WKAL_WEB_UI_PORT {web_ui["port"] if web_ui else 0}\n'
        f'#define WKAL_WEB_UI_URL {c_string(web_ui["url"] if web_ui else "")}\n'
        f'#define WKAL_WEB_UI_AUTO_OPEN {1 if (web_ui and web_ui["auto_open"]) else 0}\n'
        f'#define WKAL_HAS_SUPPRESS_APP_IDS {1 if suppress_csv else 0}\n'
        f'#define WKAL_SUPPRESS_APP_IDS {c_string(suppress_csv)}\n'
    )


def write_if_changed(path, data):
    try:
        with open(path, "rb") as f:
            if f.read() == data:
                return False
    except OSError:
        pass
    parent = os.path.dirname(os.path.abspath(path))
    os.makedirs(parent, exist_ok=True)
    fd, tmp_path = tempfile.mkstemp(prefix=".tmp-", dir=parent)
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(data)
        os.chmod(tmp_path, 0o644)
        os.replace(tmp_path, path)
    except BaseException:
        try:
            os.unlink(tmp_path)
        except OSError:
            pass
        raise
    return True


def sync_profile_header(profile=None, dest=PROFILE_HEADER):
    if profile is None:
        profile = load_profile()
    return write_if_changed(dest, header_text(profile).encode("utf-8"))


def flat_fields(profile):
    payload = profile.get("payload") or {}
    pkg = profile.get("package") or {}
    payload_dests = [p["dest"] for p in profile.get("payloads") or []]
    web_ui = profile.get("web_ui")
    suppress_csv = ",".join(profile.get("suppress_app_ids") or [])
    return {
        "id": profile["id"],
        "kind": profile.get("kind", "shortcut"),
        "variant_of": profile["variant_of"],
        "source_path": profile["source_path"],
        "app_name": profile["app_name"],
        "author": profile.get("author") or "",
        "app_version": profile.get("app_version") or "",
        "title_id": profile["title_id"],
        "port": str(profile["port"]),
        "thread_name": profile["thread_name"],
        "elf_prefix": profile["elf_prefix"],
        "icon_path": profile["icon_path"],
        "placement": profile.get("placement") or "media",
        "display_location": str(profile["display_location"] or 0),
        "sort_priority": str(profile["sort_priority"] or 0),
        "home_placement": "1" if (profile["display_location"] or profile["sort_priority"]) else "0",
        "hide_after_launch": "1" if profile["hide_after_launch"] else "0",
        "web_ui_port": str(web_ui["port"] if web_ui else 0),
        "web_ui_url": web_ui["url"] if web_ui else "",
        "web_ui_probe_url": web_ui["probe_url"] if web_ui else "",
        "web_ui_origin": web_ui["origin"] if web_ui else "",
        "web_ui_auto_open": "1" if (web_ui and web_ui["auto_open"]) else "0",
        "suppress_app_ids": suppress_csv,
        "deps_dir": profile["deps_dir"],
        "deps_stamp": profile["deps_stamp"],
        "launcher_name": profile["launcher_name"],
        "launcher_bin": profile["launcher_bin"],
        "launcher_work": profile["launcher_work"],
        "payload_count": str(len(profile.get("payloads") or [])),
        "payload_name": payload.get("name", ""),
        "payload_process_name": payload.get("process_name", ""),
        "payload_deduplicate": "1" if payload.get("deduplicate") else "0",
        "payload_source": payload.get("source", pkg.get("source", "")),
        "payload_repo": payload.get("repo", pkg.get("repo", "")),
        "payload_tag": payload.get("tag", pkg.get("tag", "")),
        "payload_asset": payload.get("asset", pkg.get("asset", "")),
        "payload_sha256": payload.get("sha256", pkg.get("sha256", "")),
        "payload_dest": payload.get("dest", ""),
        "payload_dests": " ".join(payload_dests),
        "package_install_dir": pkg.get("install_dir", ""),
        "package_zip_root": pkg.get("zip_root", ""),
        "package_size": str(pkg.get("size", 0)),
        "package_url": pkg.get("url", ""),
    }


def make_vars_text(profile):
    if profile.get("kind") != "shortcut":
        raise ProfileError(
            f"Profile {profile['id']!r} is a {profile.get('kind')!r} package installed directly by Nano Store; "
            "it does not build a WebKit shortcut ELF"
        )
    fields = flat_fields(profile)
    def mk_escape(val):
        return val.replace("$", "$$")
    return (
        "# Auto-generated by tools/profile_config.py - do not edit.\n"
        f"PROFILE_ID := {mk_escape(fields['id'])}\n"
        f"PROFILE_FILE := {mk_escape(fields['source_path'])}\n"
        f"PROFILE_ICON := {mk_escape(fields['icon_path'])}\n"
        f"PAYLOAD_BIN := {mk_escape(fields['payload_dest'])}\n"
        f"PAYLOAD_BINS := {mk_escape(fields['payload_dests'])}\n"
        f"PAYLOAD_DEPS_STAMP := {mk_escape(fields['deps_stamp'])}\n"
        f"PAYLOAD_LAUNCHER := {mk_escape(fields['launcher_bin'])}\n"
        f"PAYLOAD_LAUNCHER_NAME := {mk_escape(fields['launcher_name'])}\n"
        f"PROFILE_DISPLAY_LOCATION := {mk_escape(fields['display_location'])}\n"
        f"PROFILE_SORT_PRIORITY := {mk_escape(fields['sort_priority'])}\n"
        f"PROFILE_HOME_PLACEMENT := {mk_escape(fields['home_placement'])}\n"
        f"PROFILE_WEB_UI_AUTO_OPEN := {mk_escape(fields['web_ui_auto_open'])}\n"
        f"PROFILE_SUPPRESS_APP_IDS := {mk_escape(fields['suppress_app_ids'])}\n"
    )


def sync_make_vars(profile, dest):
    return write_if_changed(dest, make_vars_text(profile).encode("utf-8"))


def validate_all_profiles(profiles_dir=PROFILES_DIR):
    paths = sorted(glob.glob(os.path.join(profiles_dir, "*.json")))
    if not paths:
        raise ProfileError(f"No profile JSON files found in {profiles_dir}")

    loaded = []
    by_id = {}
    seen_elf_prefixes = {}

    for path in paths:
        p = load_profile(path, env={})
        pid = p["id"]
        tid = p["title_id"]
        port = p["port"]
        elf_prefix = p["elf_prefix"]
        is_shortcut = p.get("kind", "shortcut") == "shortcut"

        if tid in RESERVED_UPSTREAM_TITLE_IDS:
            raise ProfileError(
                f"Profile {pid!r} title_id {tid} collides with {RESERVED_UPSTREAM_TITLE_IDS[tid]}"
            )
        if is_shortcut and port in RESERVED_UPSTREAM_PORTS:
            raise ProfileError(
                f"Profile {pid!r} port {port} collides with {RESERVED_UPSTREAM_PORTS[port]}"
            )
        if pid in by_id:
            raise ProfileError(f"Duplicate profile id {pid!r} in {path} and {by_id[pid]['source_path']}")
        if is_shortcut and elf_prefix in seen_elf_prefixes:
            raise ProfileError(
                f"Duplicate elf_prefix {elf_prefix!r} in {pid!r} and {seen_elf_prefixes[elf_prefix]!r}"
            )

        if is_shortcut:
            for idx, item in enumerate(p["payloads"]):
                if item["source"] == "github" and not item["sha256"]:
                    raise ProfileError(
                        f"Checked-in GitHub profile {pid!r} payload[{idx}] ({item['name']}) must pin sha256"
                    )
                if item["source"] == "github" and item["archive_member"] and not item["asset_sha256"]:
                    raise ProfileError(
                        f"Checked-in GitHub archive profile {pid!r} payload[{idx}] ({item['name']}) must pin asset_sha256"
                    )
            seen_elf_prefixes[elf_prefix] = pid
        else:
            pkg = p.get("package") or {}
            if not pkg.get("sha256"):
                raise ProfileError(
                    f"Checked-in homebrew_zip profile {pid!r} must pin package.sha256"
                )

        by_id[pid] = p
        loaded.append(p)

    # Validate identity uniqueness across base profiles and exact identity match for variants.
    seen_title_ids = {}
    seen_ports = {}
    seen_threads = {}

    for p in loaded:
        if p["variant_of"]:
            continue
        pid = p["id"]
        tid = p["title_id"]
        port = p["port"]
        thread = p["thread_name"]
        is_shortcut = p.get("kind", "shortcut") == "shortcut"

        if tid in seen_title_ids:
            raise ProfileError(f"Duplicate title_id {tid} in {pid!r} and {seen_title_ids[tid]!r}")
        seen_title_ids[tid] = pid

        if is_shortcut:
            if port in seen_ports:
                raise ProfileError(f"Duplicate port {port} in {pid!r} and {seen_ports[port]!r}")
            if thread in seen_threads:
                raise ProfileError(f"Duplicate thread_name {thread!r} in {pid!r} and {seen_threads[thread]!r}")
            seen_ports[port] = pid
            seen_threads[thread] = pid

    for p in loaded:
        base_id = p["variant_of"]
        if not base_id:
            continue
        pid = p["id"]
        base = by_id.get(base_id)
        if base is None:
            raise ProfileError(f"Profile {pid!r} declares variant_of={base_id!r}, which does not exist")
        if base["variant_of"]:
            raise ProfileError(
                f"Profile {pid!r} cannot chain variant_of={base_id!r} (already a variant of {base['variant_of']!r})"
            )
        for field in ("title_id", "port", "thread_name"):
            if p[field] != base[field]:
                raise ProfileError(
                    f"Variant {pid!r} {field}={p[field]!r} must match base profile {base_id!r} ({base[field]!r})"
                )

    for p in loaded:
        for sup_tid in p.get("suppress_app_ids") or []:
            if sup_tid in seen_title_ids:
                raise ProfileError(
                    f"Profile {p['id']!r} suppress_app_ids entry {sup_tid} collides with profile {seen_title_ids[sup_tid]!r}"
                )

    return loaded


def main(argv=None):
    parser = argparse.ArgumentParser(description="Resolve and export PS5 WebKit shortcut build profiles.")
    parser.add_argument("--profile", default=None, help="Profile name (under profiles/) or path to JSON.")
    parser.add_argument("--sync-header", action="store_true", help="Write include/wkali_profile.h if changed.")
    parser.add_argument("--header-out", default=PROFILE_HEADER, help="Destination path for --sync-header.")
    parser.add_argument("--write-mk", default=None, help="Write Make variable definitions to this path if changed.")
    parser.add_argument("--get", default=None, help="Print one flattened field value.")
    parser.add_argument("--shell", action="store_true", help="Emit POSIX shell variable assignments.")
    parser.add_argument("--json", action="store_true", help="Emit resolved profile JSON.")
    parser.add_argument("--validate-all", action="store_true", help="Validate all profiles/*.json.")
    parser.add_argument("--list", action="store_true", help="List available profile IDs (default profile and its variants first).")
    args = parser.parse_args(argv)

    try:
        if args.list:
            profiles = [p for p in validate_all_profiles() if p.get("kind", "shortcut") == "shortcut"]
            default_group = []
            others = []
            for p in profiles:
                if p["id"] == DEFAULT_PROFILE:
                    default_group.insert(0, p["id"])
                elif p["variant_of"] == DEFAULT_PROFILE:
                    default_group.append(p["id"])
                else:
                    others.append(p["id"])
            if default_group and default_group[0] == DEFAULT_PROFILE:
                default_group = [DEFAULT_PROFILE] + sorted(default_group[1:])
            else:
                default_group.sort()
            for pid in default_group + sorted(others):
                print(pid)
            return 0

        if args.validate_all:
            profiles = validate_all_profiles()
            print(f"Validated {len(profiles)} profile(s): {', '.join(p['id'] for p in profiles)}")
            return 0

        profile = load_profile(args.profile)

        if args.sync_header:
            sync_profile_header(profile, dest=args.header_out)
        if args.write_mk:
            sync_make_vars(profile, dest=args.write_mk)

        if args.get is not None:
            fields = flat_fields(profile)
            if args.get not in fields:
                raise ProfileError(f"Unknown field {args.get!r}; valid: {', '.join(sorted(fields))}")
            print(fields[args.get])
        elif args.shell:
            for key, value in flat_fields(profile).items():
                print(f"PROFILE_{key.upper()}={shlex.quote(value)}")
        elif args.json:
            print(json.dumps(profile, indent=2))
        elif not args.sync_header and not args.write_mk:
            print(json.dumps(profile, indent=2))
    except ProfileError as exc:
        print(f"Error: {exc}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())

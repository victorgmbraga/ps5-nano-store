#!/usr/bin/env bash
# Fetch and SHA-256-verify owendswang/ps5-web-browser-fullscreen for PS5 Nano Store.
# Cached under build/deps/browser-fullscreen/ for offline rebuilds.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
REPO="owendswang/ps5-web-browser-fullscreen"
TAG="v0.1b"
ASSET="web-browser-fullscreen-v0.1b.elf"
PINNED_SHA256="520977607a22ecdf51c8d8b75360486026e0bd8780ded8026c3456fac7997a97"
DEST="$ROOT/build/deps/browser-fullscreen/$ASSET"

python3 - "$REPO" "$TAG" "$ASSET" "$PINNED_SHA256" "$DEST" <<'PY'
import gzip
import hashlib
import os
import sys
import time
import urllib.request

repo, tag, asset, expected_sha, dest = sys.argv[1:6]
expected_sha = expected_sha.lower()
sidecar = dest + ".sha256"


def sha256_file(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


if os.path.isfile(dest) and sha256_file(dest) == expected_sha:
    with open(sidecar, "w", encoding="utf-8") as f:
        f.write(f"{tag} {expected_sha}\n")
    print(f"{asset} already present and verified ({tag}).")
    sys.exit(0)

url = f"https://github.com/{repo}/releases/download/{tag}/{asset}"
print(f"Downloading {url} ...")

last_err = None
data = None
for attempt in range(5):
    req = urllib.request.Request(
        url,
        headers={
            "User-Agent": "ps5-nano-store-build",
            "Accept-Encoding": "gzip",
        },
    )
    try:
        with urllib.request.urlopen(req, timeout=60) as resp:
            raw = resp.read()
            if resp.headers.get("Content-Encoding", "").strip().lower() == "gzip":
                raw = gzip.decompress(raw)
            data = raw
            break
    except Exception as exc:
        last_err = exc
        if attempt + 1 < 5:
            time.sleep(1 + attempt)

if data is None:
    print(f"Error: failed to download {url} ({last_err}).", file=sys.stderr)
    sys.exit(1)

actual_sha = hashlib.sha256(data).hexdigest()
if actual_sha != expected_sha:
    print(
        f"Error: {asset} sha256 mismatch (got {actual_sha}, expected {expected_sha}).",
        file=sys.stderr,
    )
    sys.exit(1)

os.makedirs(os.path.dirname(dest), exist_ok=True)
tmp = dest + ".tmp"
with open(tmp, "wb") as f:
    f.write(data)
os.replace(tmp, dest)
with open(sidecar, "w", encoding="utf-8") as f:
    f.write(f"{tag} {actual_sha}\n")
print(f"{asset} verified ({actual_sha}): {dest}")
PY

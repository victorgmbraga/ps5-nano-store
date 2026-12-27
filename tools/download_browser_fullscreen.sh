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
import hashlib
import os
import sys
import tempfile
import time
import urllib.request
import zlib

repo, tag, asset, expected_sha, dest = sys.argv[1:6]
expected_sha = expected_sha.lower()
sidecar = dest + ".sha256"
MAX_DOWNLOAD_BYTES = 8 * 1024 * 1024


class _HttpsOnlyRedirectHandler(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        if not str(newurl).lower().startswith("https://"):
            raise ValueError(f"Refusing non-HTTPS redirect target: {newurl}")
        return super().redirect_request(req, fp, code, msg, headers, newurl)


_HTTPS_OPENER = urllib.request.build_opener(_HttpsOnlyRedirectHandler)


def write_atomic(path, payload, binary=True):
    parent = os.path.dirname(os.path.abspath(path))
    os.makedirs(parent, exist_ok=True)
    fd, tmp_path = tempfile.mkstemp(prefix=".tmp-", dir=parent)
    mode = "wb" if binary else "w"
    kwargs = {} if binary else {"encoding": "utf-8"}
    try:
        with os.fdopen(fd, mode, **kwargs) as f:
            f.write(payload)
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


if os.path.isfile(dest) and sha256_file(dest) == expected_sha:
    write_atomic(sidecar, f"{tag} {expected_sha}\n", binary=False)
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
        with _HTTPS_OPENER.open(req, timeout=60) as resp:
            is_gzip = resp.headers.get("Content-Encoding", "").strip().lower() == "gzip"
            decomp = zlib.decompressobj(16 + zlib.MAX_WBITS) if is_gzip else None
            chunks = []
            total_wire = 0
            total_out = 0
            while True:
                chunk = resp.read(1 << 16)
                if not chunk:
                    break
                total_wire += len(chunk)
                if total_wire > MAX_DOWNLOAD_BYTES:
                    raise ValueError(f"Download exceeds {MAX_DOWNLOAD_BYTES} bytes limit")
                if decomp is not None:
                    out = decomp.decompress(chunk, MAX_DOWNLOAD_BYTES - total_out + 1)
                    total_out += len(out)
                    if total_out > MAX_DOWNLOAD_BYTES or decomp.unconsumed_tail:
                        raise ValueError(f"Decompressed download exceeds {MAX_DOWNLOAD_BYTES} bytes limit")
                    chunks.append(out)
                else:
                    chunks.append(chunk)
            if decomp is not None:
                tail = decomp.flush(MAX_DOWNLOAD_BYTES - total_out + 1)
                total_out += len(tail)
                if total_out > MAX_DOWNLOAD_BYTES:
                    raise ValueError(f"Decompressed download exceeds {MAX_DOWNLOAD_BYTES} bytes limit")
                chunks.append(tail)
            data = b"".join(chunks)
            break
    except ValueError:
        raise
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

write_atomic(dest, data, binary=True)
write_atomic(sidecar, f"{tag} {actual_sha}\n", binary=False)
print(f"{asset} verified ({actual_sha}): {dest}")
PY

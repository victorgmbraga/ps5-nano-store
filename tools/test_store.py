#!/usr/bin/env python3
"""Compile and run host unit tests for PS5 Nano Store C modules."""

import os
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def main():
    sources = [
        os.path.join(ROOT, "tools", "test_store.c"),
        os.path.join(ROOT, "store", "sha256.c"),
        os.path.join(ROOT, "store", "manifest_parse.c"),
        os.path.join(ROOT, "store", "installed_scan.c"),
        os.path.join(ROOT, "store", "dns_fallback.c"),
    ]
    with tempfile.TemporaryDirectory() as tmp:
        bin_path = os.path.join(tmp, "test_store")
        cmd = [
            "cc",
            "-O2",
            "-Wall",
            "-Wextra",
            "-Werror",
            f"-I{os.path.join(ROOT, 'store')}",
            *sources,
            "-o",
            bin_path,
        ]
        subprocess.run(cmd, check=True)
        subprocess.run([bin_path, tmp], check=True)

    print("Store checks passed: SHA-256, manifest security, request parsers, scan/update planner, repo migration and DNS fallback.")
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Compile and run host unit tests for src/app_suppress.c."""

import os
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def find_cc():
    for cc in ("cc", "clang", "gcc"):
        path = shutil.which(cc)
        if path:
            return path
    raise SystemExit("Error: no host C compiler found (cc/clang/gcc).")


def main():
    cc = find_cc()
    with tempfile.TemporaryDirectory(prefix="wkal-suppress-test-") as tmp:
        bin_path = os.path.join(tmp, "test_app_suppress")
        cmd = [
            cc,
            "-Wall",
            "-Wextra",
            "-Werror",
            "-O2",
            "-DWKAL_APP_SUPPRESS_HOST_TEST",
            f"-I{os.path.join(ROOT, 'include')}",
            os.path.join(ROOT, "tools", "test_app_suppress.c"),
            os.path.join(ROOT, "src", "app_suppress.c"),
            "-o",
            bin_path,
        ]
        work = os.path.join(tmp, "work")
        os.makedirs(work)
        subprocess.run(cmd, check=True)
        subprocess.run([bin_path, work], check=True)

    print("App suppression checks passed: ENOTDIR blocker, existing-app replacement, symlink refusal and safe release.")
    return 0


if __name__ == "__main__":
    sys.exit(main())

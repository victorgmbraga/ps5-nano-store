#!/usr/bin/env python3
"""Compile and run host unit tests for PS5 Nano Store C modules."""

import os
import subprocess
import sys
import tempfile
import zipfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
COMMON = os.path.join(ROOT, "third_party", "ps5-webkit-remote-loader", "installer", "common")


def build_zip_fixtures(tmp):
    """Create valid and malicious .zip fixtures for store/zip_extract.c unit tests."""
    # 1. Valid homebrew package (mix of Stored + Deflated + nested directories)
    valid_zip = os.path.join(tmp, "valid_ppsa99000.zip")
    with zipfile.ZipFile(valid_zip, "w") as zf:
        zf.writestr("PPSA99000/", "")
        zf.writestr("PPSA99000/sce_sys/", "")
        zf.writestr("PPSA99000/assets/audio/", "")
        zi_store = zipfile.ZipInfo("PPSA99000/assets/audio/index.txt")
        zi_store.compress_type = zipfile.ZIP_STORED
        zf.writestr(zi_store, b"stored-audio-index\n")
        zi_def = zipfile.ZipInfo("PPSA99000/eboot.bin")
        zi_def.compress_type = zipfile.ZIP_DEFLATED
        zf.writestr(zi_def, b"\x7fELF" + (b"PROSPERO-EBOOT-DATA" * 2048))
        zi_param = zipfile.ZipInfo("PPSA99000/sce_sys/param.json")
        zi_param.compress_type = zipfile.ZIP_DEFLATED
        zf.writestr(zi_param, b'{"titleId":"PPSA99000","titleName":"ProsperoStore"}')

    # 2. Valid upgrade zip (newer eboot.bin content)
    upgrade_zip = os.path.join(tmp, "upgrade_ppsa99000.zip")
    with zipfile.ZipFile(upgrade_zip, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("PPSA99000/eboot.bin", b"\x7fELFUPGRADED-V2")
        zf.writestr("PPSA99000/sce_sys/param.json", b'{"titleId":"PPSA99000","titleName":"ProsperoStore"}')

    # 3. Path traversal zip (../escape.txt)
    trav_zip = os.path.join(tmp, "traversal.zip")
    with zipfile.ZipFile(trav_zip, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("PPSA99000/../escape.txt", b"owned")

    # 4. Unix symlink zip
    sym_zip = os.path.join(tmp, "symlink.zip")
    with zipfile.ZipFile(sym_zip, "w") as zf:
        zi = zipfile.ZipInfo("PPSA99000/link")
        zi.create_system = 3
        zi.external_attr = (0o120777 << 16)
        zf.writestr(zi, b"/etc/passwd")

    # 5. Missing eboot.bin zip
    missing_zip = os.path.join(tmp, "missing_eboot.zip")
    with zipfile.ZipFile(missing_zip, "w", compression=zipfile.ZIP_DEFLATED) as zf:
        zf.writestr("PPSA99000/sce_sys/param.json", b'{"titleId":"PPSA99000","titleName":"ProsperoStore"}')

    # 6. Corrupt CRC-32 zip (flip a byte in stored payload after writing)
    bad_crc_zip = os.path.join(tmp, "bad_crc.zip")
    with zipfile.ZipFile(bad_crc_zip, "w", compression=zipfile.ZIP_STORED) as zf:
        zf.writestr("PPSA99000/eboot.bin", b"CORRUPT_ME_PAYLOAD")
        zf.writestr("PPSA99000/sce_sys/param.json", b'{"titleId":"PPSA99000","titleName":"ProsperoStore"}')
    with open(bad_crc_zip, "rb") as f:
        raw = bytearray(f.read())
    idx = raw.find(b"CORRUPT_ME_PAYLOAD")
    assert idx != -1
    raw[idx] ^= 0xFF
    with open(bad_crc_zip, "wb") as f:
        f.write(raw)

    # 7. Stored entry claiming smaller uncompressed size than compressed size
    mismatch_zip = os.path.join(tmp, "stored_mismatch.zip")
    with zipfile.ZipFile(mismatch_zip, "w", compression=zipfile.ZIP_STORED) as zf:
        zf.writestr("PPSA99000/eboot.bin", b"STORED_SIZE_MISMATCH_PAYLOAD")
        zf.writestr("PPSA99000/sce_sys/param.json", b'{"titleId":"PPSA99000","titleName":"ProsperoStore"}')
    with open(mismatch_zip, "rb") as f:
        mraw = bytearray(f.read())
    cd_idx = mraw.find(b"PK\x01\x02")
    assert cd_idx != -1
    # Overwrite central-directory uncompressed size (offset +24) to 1 != comp_size
    mraw[cd_idx + 24 : cd_idx + 28] = (1).to_bytes(4, "little")
    with open(mismatch_zip, "wb") as f:
        f.write(mraw)

    # 8. Unix FIFO special file zip
    fifo_zip = os.path.join(tmp, "fifo.zip")
    with zipfile.ZipFile(fifo_zip, "w") as zf:
        zi = zipfile.ZipInfo("PPSA99000/pipe")
        zi.create_system = 3
        zi.external_attr = (0o010644 << 16)
        zf.writestr(zi, b"")

    # 9. LFH compression method mismatch vs central directory
    lfh_zip = os.path.join(tmp, "lfh_method_mismatch.zip")
    with zipfile.ZipFile(lfh_zip, "w", compression=zipfile.ZIP_STORED) as zf:
        zf.writestr("PPSA99000/eboot.bin", b"LFH_METHOD_MISMATCH")
        zf.writestr("PPSA99000/sce_sys/param.json", b'{"titleId":"PPSA99000","titleName":"ProsperoStore"}')
    with open(lfh_zip, "rb") as f:
        lraw = bytearray(f.read())
    lfh_idx = lraw.find(b"PK\x03\x04")
    assert lfh_idx != -1
    # Overwrite LFH compression method (offset +8) to 8 (DEFLATE) while CD says 0 (STORED)
    lraw[lfh_idx + 8 : lfh_idx + 10] = (8).to_bytes(2, "little")
    with open(lfh_zip, "wb") as f:
        f.write(lraw)

    # 10. Excessively nested path (> 16 segments) must be rejected before extraction
    deep_zip = os.path.join(tmp, "deep_nest.zip")
    deep_rel = "PPSA99000/" + "/".join(f"d{i}" for i in range(17)) + "/file.bin"
    with zipfile.ZipFile(deep_zip, "w", compression=zipfile.ZIP_STORED) as zf:
        zf.writestr("PPSA99000/eboot.bin", b"\x7fELFDEEP")
        zf.writestr("PPSA99000/sce_sys/param.json", b'{"titleId":"PPSA99000","titleName":"ProsperoStore"}')
        zf.writestr(deep_rel, b"too-deep")

    # 11. LFH encrypted bit set while central directory flag is 0
    lfh_enc_zip = os.path.join(tmp, "lfh_encrypted.zip")
    with zipfile.ZipFile(lfh_enc_zip, "w", compression=zipfile.ZIP_STORED) as zf:
        zf.writestr("PPSA99000/eboot.bin", b"LFH_ENCRYPTED_BIT")
        zf.writestr("PPSA99000/sce_sys/param.json", b'{"titleId":"PPSA99000","titleName":"ProsperoStore"}')
    with open(lfh_enc_zip, "rb") as f:
        eraw = bytearray(f.read())
    elfh_idx = eraw.find(b"PK\x03\x04")
    assert elfh_idx != -1
    eraw[elfh_idx + 6] |= 0x01
    with open(lfh_enc_zip, "wb") as f:
        f.write(eraw)


def main():
    sources = [
        os.path.join(ROOT, "tools", "test_store.c"),
        os.path.join(ROOT, "store", "sha256.c"),
        os.path.join(ROOT, "store", "manifest_parse.c"),
        os.path.join(ROOT, "store", "installed_scan.c"),
        os.path.join(ROOT, "store", "dns_fallback.c"),
        os.path.join(ROOT, "store", "zip_extract.c"),
        os.path.join(COMMON, "inflate.c"),
    ]
    with tempfile.TemporaryDirectory() as tmp:
        build_zip_fixtures(tmp)
        bin_path = os.path.join(tmp, "test_store")
        cmd = [
            "cc",
            "-O2",
            "-Wall",
            "-Wextra",
            "-Werror",
            f"-I{os.path.join(ROOT, 'store')}",
            f"-I{COMMON}",
            *sources,
            "-o",
            bin_path,
        ]
        subprocess.run(cmd, check=True)
        subprocess.run([bin_path, tmp], check=True)

    print("Store checks passed: SHA-256, manifest security, packages, ZIP extractor, request parsers, scan/update planner, repo migration and DNS fallback.")
    return 0


if __name__ == "__main__":
    sys.exit(main())

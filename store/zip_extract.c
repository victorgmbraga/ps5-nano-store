// SPDX-License-Identifier: GPL-3.0-or-later
/* Hardened ZIP extractor for native PS5 homebrew packages (ShadowMountPlus).
 * Supports Stored (0) and raw-DEFLATE (8 via puff.c) entries with strict path
 * sanitization, symlink refusal, zip-bomb caps, IEEE CRC-32 verification,
 * 0777 permissions (required by PS5/ShadowMountPlus), and atomic staging swap. */

#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "inflate.h"
#include "installed_scan.h"
#include "zip_extract.h"

#define ZIP_SIG_LFH  0x04034b50u
#define ZIP_SIG_CD   0x02014b50u
#define ZIP_SIG_EOCD 0x06054b50u

#define ZIP_MAX_ENTRIES         4096u
#define ZIP_MAX_ENTRY_UNCOMP    (128u * 1024u * 1024u)
#define ZIP_MAX_TOTAL_UNCOMP    (512u * 1024u * 1024u)
#define ZIP_EOCD_SCAN_LIMIT     65557u
#define ZIP_IO_CHUNK            65536u
#define ZIP_MAX_PATH_LEN        384u

static void set_err(char *buf, size_t cap, const char *msg) {
    if (buf && cap > 0) snprintf(buf, cap, "%s", msg);
}

static uint16_t rd_u16(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd_u32(const uint8_t *p) {
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

static uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len) {
    crc = ~crc;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint32_t)data[i];
        for (int b = 0; b < 8; b++) {
            uint32_t mask = (uint32_t)-(int32_t)(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

static int remove_tree_safe(const char *path, int depth) {
    if (depth > 16) return -1;
    struct stat st;
    if (lstat(path, &st) != 0) {
        return errno == ENOENT ? 0 : -1;
    }
    if (S_ISLNK(st.st_mode) || !S_ISDIR(st.st_mode)) {
        return unlink(path);
    }

    DIR *dir = opendir(path);
    if (!dir) return -1;
    struct dirent *ent;
    int err = 0;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        char child[512];
        int n = snprintf(child, sizeof(child), "%s/%s", path, ent->d_name);
        if (n <= 0 || (size_t)n >= sizeof(child)) {
            err = -1;
            continue;
        }
        if (remove_tree_safe(child, depth + 1) != 0) err = -1;
    }
    closedir(dir);
    if (rmdir(path) != 0 && errno != ENOENT) err = -1;
    return err;
}

static int mkdir_p_777(const char *path) {
    if (!path || !path[0]) return -1;
    char tmp[512];
    int n = snprintf(tmp, sizeof(tmp), "%s", path);
    if (n <= 0 || (size_t)n >= sizeof(tmp)) return -1;

    size_t len = (size_t)n;
    while (len > 1 && tmp[len - 1] == '/') {
        tmp[--len] = '\0';
    }

    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            struct stat st;
            if (lstat(tmp, &st) == 0) {
                if (!S_ISDIR(st.st_mode)) return -1;
            } else {
                if (mkdir(tmp, 0777) != 0 && errno != EEXIST) return -1;
                (void)chmod(tmp, 0777);
            }
            *p = '/';
        }
    }
    struct stat st;
    if (lstat(tmp, &st) == 0) {
        if (!S_ISDIR(st.st_mode)) return -1;
    } else {
        if (mkdir(tmp, 0777) != 0 && errno != EEXIST) return -1;
    }
    (void)chmod(tmp, 0777);
    return 0;
}

static int valid_single_segment(const char *s) {
    if (!s || !s[0]) return 0;
    if (strcmp(s, ".") == 0 || strcmp(s, "..") == 0) return 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p < 0x20u || *p == '/' || *p == '\\') return 0;
    }
    return 1;
}

/* Validate a raw ZIP filename and strip optional zip_root prefix.
 * Returns:
 *   1 if the entry is the root directory itself (caller skips),
 *   0 if valid (normalized relative path written to out_rel, *is_dir set),
 *  -1 if invalid / unsafe. */
static int sanitize_zip_entry(const char *raw_name,
                              size_t raw_len,
                              const char *zip_root,
                              char *out_rel,
                              size_t out_cap,
                              int *is_dir) {
    if (!raw_name || raw_len == 0 || raw_len >= ZIP_MAX_PATH_LEN) return -1;
    for (size_t i = 0; i < raw_len; i++) {
        unsigned char ch = (unsigned char)raw_name[i];
        if (ch < 0x20u || ch == '\\') return -1;
    }
    if (raw_name[0] == '/') return -1;

    char name[ZIP_MAX_PATH_LEN];
    memcpy(name, raw_name, raw_len);
    name[raw_len] = '\0';

    int dir_flag = (name[raw_len - 1] == '/');
    while (raw_len > 0 && name[raw_len - 1] == '/') {
        name[--raw_len] = '\0';
    }
    if (raw_len == 0) return -1;

    /* Validate every path segment against ".", "..", and empty segments ("//"). */
    const char *seg = name;
    while (*seg) {
        const char *slash = strchr(seg, '/');
        size_t slen = slash ? (size_t)(slash - seg) : strlen(seg);
        if (slen == 0) return -1;
        if ((slen == 1 && seg[0] == '.') ||
            (slen == 2 && seg[0] == '.' && seg[1] == '.')) {
            return -1;
        }
        if (!slash) break;
        seg = slash + 1;
    }

    const char *rel = name;
    if (zip_root && zip_root[0] != '\0') {
        size_t rlen = strlen(zip_root);
        if (strcmp(name, zip_root) == 0) {
            if (!dir_flag) return -1;
            *is_dir = 1;
            out_rel[0] = '\0';
            return 1;
        }
        if (strncmp(name, zip_root, rlen) != 0 || name[rlen] != '/') {
            return -1;
        }
        rel = name + rlen + 1;
        if (rel[0] == '\0') {
            *is_dir = 1;
            out_rel[0] = '\0';
            return 1;
        }
    }

    if (strlen(rel) + 1 > out_cap) return -1;
    snprintf(out_rel, out_cap, "%s", rel);
    *is_dir = dir_flag;
    return 0;
}

static int find_eocd(FILE *fp,
                     uint64_t file_size,
                     uint16_t *out_entries,
                     uint32_t *out_cd_size,
                     uint32_t *out_cd_offset,
                     char *err_buf,
                     size_t err_cap) {
    if (file_size < 22u) {
        set_err(err_buf, err_cap, "ZIP archive too small");
        return -1;
    }

    size_t scan_len = file_size < ZIP_EOCD_SCAN_LIMIT ? (size_t)file_size : ZIP_EOCD_SCAN_LIMIT;
    uint8_t *tail = (uint8_t *)malloc(scan_len);
    if (!tail) {
        set_err(err_buf, err_cap, "Out of memory scanning ZIP directory");
        return -1;
    }

    if (fseeko(fp, (off_t)(file_size - (uint64_t)scan_len), SEEK_SET) != 0 ||
        fread(tail, 1, scan_len, fp) != scan_len) {
        free(tail);
        set_err(err_buf, err_cap, "Failed reading ZIP trailer");
        return -1;
    }

    for (size_t pos = scan_len - 22u; ; pos--) {
        if (rd_u32(tail + pos) == ZIP_SIG_EOCD) {
            uint16_t disk_num = rd_u16(tail + pos + 4);
            uint16_t cd_disk = rd_u16(tail + pos + 6);
            uint16_t disk_entries = rd_u16(tail + pos + 8);
            uint16_t total_entries = rd_u16(tail + pos + 10);
            uint32_t cd_size = rd_u32(tail + pos + 12);
            uint32_t cd_offset = rd_u32(tail + pos + 16);
            uint16_t comment_len = rd_u16(tail + pos + 20);

            if (pos + 22u + (size_t)comment_len == scan_len) {
                free(tail);
                if (disk_num != 0 || cd_disk != 0 || disk_entries != total_entries) {
                    set_err(err_buf, err_cap, "Multi-disk ZIP archives are not supported");
                    return -1;
                }
                if (total_entries == 0xFFFFu || cd_size == 0xFFFFFFFFu || cd_offset == 0xFFFFFFFFu) {
                    set_err(err_buf, err_cap, "ZIP64 archives are not supported");
                    return -1;
                }
                if (total_entries == 0 || total_entries > ZIP_MAX_ENTRIES) {
                    set_err(err_buf, err_cap, "ZIP archive has invalid entry count");
                    return -1;
                }
                if ((uint64_t)cd_offset + (uint64_t)cd_size > file_size) {
                    set_err(err_buf, err_cap, "ZIP central directory exceeds file bounds");
                    return -1;
                }
                *out_entries = total_entries;
                *out_cd_size = cd_size;
                *out_cd_offset = cd_offset;
                return 0;
            }
        }
        if (pos == 0) break;
    }

    free(tail);
    set_err(err_buf, err_cap, "Not a valid ZIP archive (missing EOCD)");
    return -1;
}

static int extract_stored_file(FILE *zf,
                               uint32_t size,
                               uint32_t expected_crc,
                               FILE *out_fp,
                               uint8_t *io_buf,
                               char *err_buf,
                               size_t err_cap) {
    uint32_t remaining = size;
    uint32_t crc = 0;
    while (remaining > 0) {
        size_t chunk = remaining > ZIP_IO_CHUNK ? ZIP_IO_CHUNK : (size_t)remaining;
        if (fread(io_buf, 1, chunk, zf) != chunk) {
            set_err(err_buf, err_cap, "Unexpected EOF reading stored ZIP entry");
            return -1;
        }
        crc = crc32_update(crc, io_buf, chunk);
        if (fwrite(io_buf, 1, chunk, out_fp) != chunk) {
            set_err(err_buf, err_cap, "Failed writing extracted file");
            return -1;
        }
        remaining -= (uint32_t)chunk;
    }
    if (crc != expected_crc) {
        set_err(err_buf, err_cap, "CRC-32 mismatch in stored ZIP entry");
        return -1;
    }
    return 0;
}

static int extract_deflated_file(FILE *zf,
                                 uint32_t comp_size,
                                 uint32_t uncomp_size,
                                 uint32_t expected_crc,
                                 FILE *out_fp,
                                 char *err_buf,
                                 size_t err_cap) {
    uint8_t *in_buf = (uint8_t *)malloc(comp_size > 0 ? comp_size : 1u);
    if (!in_buf) {
        set_err(err_buf, err_cap, "Out of memory reading compressed ZIP entry");
        return -1;
    }
    if (comp_size > 0 && fread(in_buf, 1, comp_size, zf) != comp_size) {
        free(in_buf);
        set_err(err_buf, err_cap, "Unexpected EOF reading compressed ZIP entry");
        return -1;
    }

    uint8_t *out_buf = (uint8_t *)malloc(uncomp_size > 0 ? uncomp_size : 1u);
    if (!out_buf) {
        free(in_buf);
        set_err(err_buf, err_cap, "Out of memory inflating ZIP entry");
        return -1;
    }

    unsigned long dest_len = (unsigned long)uncomp_size;
    unsigned long src_len = (unsigned long)comp_size;
    int prc = puff(out_buf, &dest_len, in_buf, &src_len);
    free(in_buf);

    if (prc != 0 || dest_len != (unsigned long)uncomp_size) {
        free(out_buf);
        set_err(err_buf, err_cap, "DEFLATE decompression failed");
        return -1;
    }

    uint32_t crc = crc32_update(0, out_buf, uncomp_size);
    if (crc != expected_crc) {
        free(out_buf);
        set_err(err_buf, err_cap, "CRC-32 mismatch in deflated ZIP entry");
        return -1;
    }

    size_t off = 0;
    while (off < uncomp_size) {
        size_t chunk = (uncomp_size - off) > ZIP_IO_CHUNK ? ZIP_IO_CHUNK : (uncomp_size - off);
        if (fwrite(out_buf + off, 1, chunk, out_fp) != chunk) {
            free(out_buf);
            set_err(err_buf, err_cap, "Failed writing inflated file");
            return -1;
        }
        off += chunk;
    }

    free(out_buf);
    return 0;
}

int manager_zip_extract_to_dir(const char *zip_path,
                               const char *dest_dir,
                               const char *zip_root,
                               char *err_buf,
                               size_t err_cap) {
    if (!zip_path || !zip_path[0] || !dest_dir || !dest_dir[0]) {
        set_err(err_buf, err_cap, "Invalid ZIP extraction arguments");
        return -1;
    }
    if (zip_root && zip_root[0] != '\0' && !valid_single_segment(zip_root)) {
        set_err(err_buf, err_cap, "Invalid ZIP root prefix");
        return -1;
    }

    FILE *zf = fopen(zip_path, "rb");
    if (!zf) {
        set_err(err_buf, err_cap, "Unable to open ZIP archive");
        return -1;
    }

    if (fseeko(zf, 0, SEEK_END) != 0) {
        fclose(zf);
        set_err(err_buf, err_cap, "Unable to seek ZIP archive");
        return -1;
    }
    off_t sz_off = ftello(zf);
    if (sz_off < 22 || (uint64_t)sz_off > MANAGER_MAX_ZIP_SIZE) {
        fclose(zf);
        set_err(err_buf, err_cap, "ZIP archive size out of allowed bounds");
        return -1;
    }
    uint64_t file_size = (uint64_t)sz_off;

    uint16_t entry_count = 0;
    uint32_t cd_size = 0;
    uint32_t cd_offset = 0;
    if (find_eocd(zf, file_size, &entry_count, &cd_size, &cd_offset, err_buf, err_cap) != 0) {
        fclose(zf);
        return -1;
    }

    if (cd_size == 0 || cd_size > 16u * 1024u * 1024u) {
        fclose(zf);
        set_err(err_buf, err_cap, "ZIP central directory size invalid");
        return -1;
    }

    uint8_t *cd_buf = (uint8_t *)malloc(cd_size);
    uint8_t *io_buf = (uint8_t *)malloc(ZIP_IO_CHUNK);
    if (!cd_buf || !io_buf) {
        free(cd_buf);
        free(io_buf);
        fclose(zf);
        set_err(err_buf, err_cap, "Out of memory loading ZIP directory");
        return -1;
    }

    if (fseeko(zf, (off_t)cd_offset, SEEK_SET) != 0 ||
        fread(cd_buf, 1, cd_size, zf) != cd_size) {
        free(cd_buf);
        free(io_buf);
        fclose(zf);
        set_err(err_buf, err_cap, "Failed reading ZIP central directory");
        return -1;
    }

    if (mkdir_p_777(dest_dir) != 0) {
        free(cd_buf);
        free(io_buf);
        fclose(zf);
        set_err(err_buf, err_cap, "Failed creating destination directory");
        return -1;
    }

    size_t pos = 0;
    uint64_t total_uncomp = 0;
    int rc = 0;

    for (uint16_t idx = 0; idx < entry_count; idx++) {
        if (pos + 46u > cd_size) {
            set_err(err_buf, err_cap, "Truncated ZIP central directory header");
            rc = -1;
            break;
        }
        const uint8_t *hdr = cd_buf + pos;
        if (rd_u32(hdr) != ZIP_SIG_CD) {
            set_err(err_buf, err_cap, "Corrupt ZIP central directory signature");
            rc = -1;
            break;
        }

        uint16_t flags = rd_u16(hdr + 8);
        uint16_t method = rd_u16(hdr + 10);
        uint32_t crc32 = rd_u32(hdr + 16);
        uint32_t comp_size = rd_u32(hdr + 20);
        uint32_t uncomp_size = rd_u32(hdr + 24);
        uint16_t fname_len = rd_u16(hdr + 28);
        uint16_t extra_len = rd_u16(hdr + 30);
        uint16_t comment_len = rd_u16(hdr + 32);
        uint32_t ext_attr = rd_u32(hdr + 38);
        uint32_t local_off = rd_u32(hdr + 42);

        size_t rec_len = 46u + (size_t)fname_len + (size_t)extra_len + (size_t)comment_len;
        if (pos + rec_len > cd_size) {
            set_err(err_buf, err_cap, "Truncated ZIP central directory entry");
            rc = -1;
            break;
        }
        const char *raw_name = (const char *)(hdr + 46u);
        pos += rec_len;

        if ((flags & 1u) != 0u) {
            set_err(err_buf, err_cap, "Encrypted ZIP entries are not supported");
            rc = -1;
            break;
        }
        if (comp_size == 0xFFFFFFFFu || uncomp_size == 0xFFFFFFFFu || local_off == 0xFFFFFFFFu) {
            set_err(err_buf, err_cap, "ZIP64 entries are not supported");
            rc = -1;
            break;
        }
        /* Reject Unix symlinks (S_IFLNK = 0120000). */
        uint32_t unix_type = (ext_attr >> 16) & 0170000u;
        if (unix_type == 0120000u) {
            set_err(err_buf, err_cap, "ZIP archive contains disallowed symlink");
            rc = -1;
            break;
        }

        char rel[ZIP_MAX_PATH_LEN];
        int is_dir = 0;
        int sres = sanitize_zip_entry(raw_name, fname_len, zip_root, rel, sizeof(rel), &is_dir);
        if (sres < 0) {
            set_err(err_buf, err_cap, "Unsafe or unexpected path inside ZIP archive");
            rc = -1;
            break;
        }
        if (sres == 1) {
            continue; /* Top-level root directory itself */
        }

        char out_path[512];
        int pn = snprintf(out_path, sizeof(out_path), "%s/%s", dest_dir, rel);
        if (pn <= 0 || (size_t)pn >= sizeof(out_path)) {
            set_err(err_buf, err_cap, "Extracted path too long");
            rc = -1;
            break;
        }

        if (is_dir) {
            if (mkdir_p_777(out_path) != 0) {
                set_err(err_buf, err_cap, "Failed creating extracted subdirectory");
                rc = -1;
                break;
            }
            continue;
        }

        if (method != 0u && method != 8u) {
            set_err(err_buf, err_cap, "Unsupported ZIP compression method");
            rc = -1;
            break;
        }
        if (uncomp_size > ZIP_MAX_ENTRY_UNCOMP ||
            total_uncomp + (uint64_t)uncomp_size > ZIP_MAX_TOTAL_UNCOMP) {
            set_err(err_buf, err_cap, "ZIP uncompressed size exceeds safety cap");
            rc = -1;
            break;
        }
        total_uncomp += (uint64_t)uncomp_size;

        /* Ensure parent directory exists with 0777 permissions. */
        char *last_slash = strrchr(out_path, '/');
        if (last_slash && last_slash != out_path) {
            *last_slash = '\0';
            int mk_rc = mkdir_p_777(out_path);
            *last_slash = '/';
            if (mk_rc != 0) {
                set_err(err_buf, err_cap, "Failed creating parent directory for extracted file");
                rc = -1;
                break;
            }
        }

        struct stat existing_st;
        if (lstat(out_path, &existing_st) == 0 && S_ISLNK(existing_st.st_mode)) {
            set_err(err_buf, err_cap, "Refusing to overwrite symlink during extraction");
            rc = -1;
            break;
        }

        /* Seek to Local File Header and verify data bounds. */
        uint8_t lfh[30];
        if ((uint64_t)local_off + 30u > file_size ||
            fseeko(zf, (off_t)local_off, SEEK_SET) != 0 ||
            fread(lfh, 1, sizeof(lfh), zf) != sizeof(lfh) ||
            rd_u32(lfh) != ZIP_SIG_LFH) {
            set_err(err_buf, err_cap, "Invalid ZIP local file header");
            rc = -1;
            break;
        }
        uint16_t lfh_fname_len = rd_u16(lfh + 26);
        uint16_t lfh_extra_len = rd_u16(lfh + 28);
        uint64_t data_off = (uint64_t)local_off + 30u + (uint64_t)lfh_fname_len + (uint64_t)lfh_extra_len;
        if (data_off + (uint64_t)comp_size > file_size ||
            fseeko(zf, (off_t)data_off, SEEK_SET) != 0) {
            set_err(err_buf, err_cap, "ZIP entry data exceeds archive bounds");
            rc = -1;
            break;
        }

        FILE *out_fp = fopen(out_path, "wb");
        if (!out_fp) {
            set_err(err_buf, err_cap, "Failed opening extracted output file");
            rc = -1;
            break;
        }

        int ext_rc = (method == 0u)
                         ? extract_stored_file(zf, comp_size, crc32, out_fp, io_buf, err_buf, err_cap)
                         : extract_deflated_file(zf, comp_size, uncomp_size, crc32, out_fp, err_buf, err_cap);

        int close_err = (fflush(out_fp) != 0);
        if (fclose(out_fp) != 0) close_err = 1;

        if (ext_rc != 0 || close_err) {
            (void)unlink(out_path);
            if (ext_rc == 0) set_err(err_buf, err_cap, "I/O error closing extracted file");
            rc = -1;
            break;
        }
        (void)chmod(out_path, 0777);
    }

    free(cd_buf);
    free(io_buf);
    fclose(zf);
    return rc;
}

int manager_zip_install_homebrew(const char *zip_path,
                                 const char *homebrew_root,
                                 const ManagerProfile *p,
                                 const char *version,
                                 char *err_buf,
                                 size_t err_cap) {
    if (!zip_path || !homebrew_root || !p || !p->title_id[0] || !version) {
        set_err(err_buf, err_cap, "Invalid homebrew install arguments");
        return -1;
    }

    if (mkdir_p_777(homebrew_root) != 0) {
        set_err(err_buf, err_cap, "Failed creating homebrew directory");
        return -1;
    }

    char staging_dir[320];
    char final_dir[320];
    char backup_dir[320];
    int n1 = snprintf(staging_dir, sizeof(staging_dir), "%s/.%s.staging", homebrew_root, p->title_id);
    int n2 = snprintf(final_dir, sizeof(final_dir), "%s/%s", homebrew_root, p->title_id);
    int n3 = snprintf(backup_dir, sizeof(backup_dir), "%s/.%s.old", homebrew_root, p->title_id);
    if (n1 <= 0 || (size_t)n1 >= sizeof(staging_dir) ||
        n2 <= 0 || (size_t)n2 >= sizeof(final_dir) ||
        n3 <= 0 || (size_t)n3 >= sizeof(backup_dir)) {
        set_err(err_buf, err_cap, "Homebrew path too long");
        return -1;
    }

    (void)remove_tree_safe(staging_dir, 0);

    if (manager_zip_extract_to_dir(zip_path, staging_dir, p->zip_root, err_buf, err_cap) != 0) {
        (void)remove_tree_safe(staging_dir, 0);
        return -1;
    }

    /* Verify required native PS5 homebrew files exist inside staging. */
    char check_path[384];
    struct stat st;
    snprintf(check_path, sizeof(check_path), "%s/eboot.bin", staging_dir);
    if (lstat(check_path, &st) != 0 || !S_ISREG(st.st_mode)) {
        (void)remove_tree_safe(staging_dir, 0);
        set_err(err_buf, err_cap, "Extracted archive missing eboot.bin");
        return -1;
    }
    snprintf(check_path, sizeof(check_path), "%s/sce_sys/param.json", staging_dir);
    if (lstat(check_path, &st) != 0 || !S_ISREG(st.st_mode)) {
        (void)remove_tree_safe(staging_dir, 0);
        set_err(err_buf, err_cap, "Extracted archive missing sce_sys/param.json");
        return -1;
    }

    /* Write nano_meta.txt into staging before atomic swap so installed_scan
     * immediately sees canonical metadata. */
    char meta_path[384];
    snprintf(meta_path, sizeof(meta_path), "%s/sce_sys/nano_meta.txt", staging_dir);
    FILE *mf = fopen(meta_path, "wb");
    if (!mf) {
        (void)remove_tree_safe(staging_dir, 0);
        set_err(err_buf, err_cap, "Failed writing package metadata");
        return -1;
    }
    int mrc = fprintf(mf, "profile=%s\nversion=%s\ntitle_id=%s\napp_name=%s\nkind=homebrew_zip\n",
                      p->id, version, p->title_id, p->app_name);
    if (mrc >= 0 && p->repo[0] != '\0') {
        mrc = fprintf(mf, "repo=%s\n", p->repo);
    }
    if (mrc >= 0 && p->sha256[0] != '\0') {
        mrc = fprintf(mf, "sha256=%s\n", p->sha256);
    }
    if (fclose(mf) != 0 || mrc < 0) {
        (void)remove_tree_safe(staging_dir, 0);
        set_err(err_buf, err_cap, "Failed finalizing package metadata");
        return -1;
    }
    (void)chmod(meta_path, 0777);
    (void)chmod(staging_dir, 0777);

    /* Atomically swap staging_dir into final_dir, keeping backup until success. */
    int had_existing = (lstat(final_dir, &st) == 0);
    if (had_existing) {
        (void)remove_tree_safe(backup_dir, 0);
        if (rename(final_dir, backup_dir) != 0) {
            (void)remove_tree_safe(staging_dir, 0);
            set_err(err_buf, err_cap, "Failed backing up previous installation");
            return -1;
        }
    }

    if (rename(staging_dir, final_dir) != 0) {
        if (had_existing) {
            (void)rename(backup_dir, final_dir);
        }
        (void)remove_tree_safe(staging_dir, 0);
        set_err(err_buf, err_cap, "Failed activating staged homebrew folder");
        return -1;
    }

    if (had_existing) {
        (void)remove_tree_safe(backup_dir, 0);
    }
    (void)chmod(final_dir, 0777);
    return 0;
}

// SPDX-License-Identifier: GPL-3.0-or-later
/* Hardened ZIP extractor for native PS5 homebrew packages (ShadowMountPlus).
 * Supports Stored (0) and raw-DEFLATE (8 via puff.c) entries with strict path
 * sanitization, symlink refusal, zip-bomb caps, IEEE CRC-32 verification,
 * 0777 permissions (required by PS5/ShadowMountPlus), and atomic staging swap. */

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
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
#define ZIP_MAX_PATH_DEPTH      16u
#define ZIP_MAX_REMOVE_DEPTH    32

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

/* IEEE 802.3 CRC-32 lookup table (reflected polynomial 0xEDB88320). */
static const uint32_t k_crc32_table[256] = {
    0x00000000u, 0x77073096u, 0xee0e612cu, 0x990951bau, 0x076dc419u, 0x706af48fu, 0xe963a535u, 0x9e6495a3u,
    0x0edb8832u, 0x79dcb8a4u, 0xe0d5e91eu, 0x97d2d988u, 0x09b64c2bu, 0x7eb17cbdu, 0xe7b82d07u, 0x90bf1d91u,
    0x1db71064u, 0x6ab020f2u, 0xf3b97148u, 0x84be41deu, 0x1adad47du, 0x6ddde4ebu, 0xf4d4b551u, 0x83d385c7u,
    0x136c9856u, 0x646ba8c0u, 0xfd62f97au, 0x8a65c9ecu, 0x14015c4fu, 0x63066cd9u, 0xfa0f3d63u, 0x8d080df5u,
    0x3b6e20c8u, 0x4c69105eu, 0xd56041e4u, 0xa2677172u, 0x3c03e4d1u, 0x4b04d447u, 0xd20d85fdu, 0xa50ab56bu,
    0x35b5a8fau, 0x42b2986cu, 0xdbbbc9d6u, 0xacbcf940u, 0x32d86ce3u, 0x45df5c75u, 0xdcd60dcfu, 0xabd13d59u,
    0x26d930acu, 0x51de003au, 0xc8d75180u, 0xbfd06116u, 0x21b4f4b5u, 0x56b3c423u, 0xcfba9599u, 0xb8bda50fu,
    0x2802b89eu, 0x5f058808u, 0xc60cd9b2u, 0xb10be924u, 0x2f6f7c87u, 0x58684c11u, 0xc1611dabu, 0xb6662d3du,
    0x76dc4190u, 0x01db7106u, 0x98d220bcu, 0xefd5102au, 0x71b18589u, 0x06b6b51fu, 0x9fbfe4a5u, 0xe8b8d433u,
    0x7807c9a2u, 0x0f00f934u, 0x9609a88eu, 0xe10e9818u, 0x7f6a0dbbu, 0x086d3d2du, 0x91646c97u, 0xe6635c01u,
    0x6b6b51f4u, 0x1c6c6162u, 0x856530d8u, 0xf262004eu, 0x6c0695edu, 0x1b01a57bu, 0x8208f4c1u, 0xf50fc457u,
    0x65b0d9c6u, 0x12b7e950u, 0x8bbeb8eau, 0xfcb9887cu, 0x62dd1ddfu, 0x15da2d49u, 0x8cd37cf3u, 0xfbd44c65u,
    0x4db26158u, 0x3ab551ceu, 0xa3bc0074u, 0xd4bb30e2u, 0x4adfa541u, 0x3dd895d7u, 0xa4d1c46du, 0xd3d6f4fbu,
    0x4369e96au, 0x346ed9fcu, 0xad678846u, 0xda60b8d0u, 0x44042d73u, 0x33031de5u, 0xaa0a4c5fu, 0xdd0d7cc9u,
    0x5005713cu, 0x270241aau, 0xbe0b1010u, 0xc90c2086u, 0x5768b525u, 0x206f85b3u, 0xb966d409u, 0xce61e49fu,
    0x5edef90eu, 0x29d9c998u, 0xb0d09822u, 0xc7d7a8b4u, 0x59b33d17u, 0x2eb40d81u, 0xb7bd5c3bu, 0xc0ba6cadu,
    0xedb88320u, 0x9abfb3b6u, 0x03b6e20cu, 0x74b1d29au, 0xead54739u, 0x9dd277afu, 0x04db2615u, 0x73dc1683u,
    0xe3630b12u, 0x94643b84u, 0x0d6d6a3eu, 0x7a6a5aa8u, 0xe40ecf0bu, 0x9309ff9du, 0x0a00ae27u, 0x7d079eb1u,
    0xf00f9344u, 0x8708a3d2u, 0x1e01f268u, 0x6906c2feu, 0xf762575du, 0x806567cbu, 0x196c3671u, 0x6e6b06e7u,
    0xfed41b76u, 0x89d32be0u, 0x10da7a5au, 0x67dd4accu, 0xf9b9df6fu, 0x8ebeeff9u, 0x17b7be43u, 0x60b08ed5u,
    0xd6d6a3e8u, 0xa1d1937eu, 0x38d8c2c4u, 0x4fdff252u, 0xd1bb67f1u, 0xa6bc5767u, 0x3fb506ddu, 0x48b2364bu,
    0xd80d2bdau, 0xaf0a1b4cu, 0x36034af6u, 0x41047a60u, 0xdf60efc3u, 0xa867df55u, 0x316e8eefu, 0x4669be79u,
    0xcb61b38cu, 0xbc66831au, 0x256fd2a0u, 0x5268e236u, 0xcc0c7795u, 0xbb0b4703u, 0x220216b9u, 0x5505262fu,
    0xc5ba3bbeu, 0xb2bd0b28u, 0x2bb45a92u, 0x5cb36a04u, 0xc2d7ffa7u, 0xb5d0cf31u, 0x2cd99e8bu, 0x5bdeae1du,
    0x9b64c2b0u, 0xec63f226u, 0x756aa39cu, 0x026d930au, 0x9c0906a9u, 0xeb0e363fu, 0x72076785u, 0x05005713u,
    0x95bf4a82u, 0xe2b87a14u, 0x7bb12baeu, 0x0cb61b38u, 0x92d28e9bu, 0xe5d5be0du, 0x7cdcefb7u, 0x0bdbdf21u,
    0x86d3d2d4u, 0xf1d4e242u, 0x68ddb3f8u, 0x1fda836eu, 0x81be16cdu, 0xf6b9265bu, 0x6fb077e1u, 0x18b74777u,
    0x88085ae6u, 0xff0f6a70u, 0x66063bcau, 0x11010b5cu, 0x8f659effu, 0xf862ae69u, 0x616bffd3u, 0x166ccf45u,
    0xa00ae278u, 0xd70dd2eeu, 0x4e048354u, 0x3903b3c2u, 0xa7672661u, 0xd06016f7u, 0x4969474du, 0x3e6e77dbu,
    0xaed16a4au, 0xd9d65adcu, 0x40df0b66u, 0x37d83bf0u, 0xa9bcae53u, 0xdebb9ec5u, 0x47b2cf7fu, 0x30b5ffe9u,
    0xbdbdf21cu, 0xcabac28au, 0x53b39330u, 0x24b4a3a6u, 0xbad03605u, 0xcdd70693u, 0x54de5729u, 0x23d967bfu,
    0xb3667a2eu, 0xc4614ab8u, 0x5d681b02u, 0x2a6f2b94u, 0xb40bbe37u, 0xc30c8ea1u, 0x5a05df1bu, 0x2d02ef8du
};

static uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len) {
    crc = ~crc;
    for (size_t i = 0; i < len; i++) {
        crc = (crc >> 8) ^ k_crc32_table[(crc ^ (uint32_t)data[i]) & 0xFFu];
    }
    return ~crc;
}

static int remove_tree_safe(const char *path, int depth) {
    if (depth > ZIP_MAX_REMOVE_DEPTH) return -1;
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

/* Ensure a trusted base directory (such as /data/homebrew or a staging root)
 * exists. Ancestors are checked with stat() so system symlinks like
 * /data -> /user/data or /tmp -> /private/tmp are followed cleanly; chmod 0777
 * is applied only to newly created directories and the leaf base directory. */
static int ensure_base_dir_777(const char *path) {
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
            if (stat(tmp, &st) == 0) {
                if (!S_ISDIR(st.st_mode)) return -1;
            } else {
                if (mkdir(tmp, 0777) != 0) {
                    if (errno != EEXIST || stat(tmp, &st) != 0 || !S_ISDIR(st.st_mode)) {
                        return -1;
                    }
                } else {
                    (void)chmod(tmp, 0777);
                }
            }
            *p = '/';
        }
    }
    struct stat st;
    if (stat(tmp, &st) == 0) {
        if (!S_ISDIR(st.st_mode)) return -1;
    } else {
        if (mkdir(tmp, 0777) != 0) {
            if (errno != EEXIST || stat(tmp, &st) != 0 || !S_ISDIR(st.st_mode)) {
                return -1;
            }
        }
    }
    (void)chmod(tmp, 0777);
    return 0;
}

/* Create nested relative subdirectories inside an already-created base_dir,
 * verifying every relative segment with lstat() so ZIP entries can never
 * traverse through symlinks inside the extraction tree. */
static int mkdir_rel_777(const char *base_dir, const char *rel_path) {
    if (!base_dir || !base_dir[0] || !rel_path || !rel_path[0]) return -1;
    char cur[512];
    int blen = snprintf(cur, sizeof(cur), "%s", base_dir);
    if (blen <= 0 || (size_t)blen >= sizeof(cur)) return -1;
    size_t cur_len = (size_t)blen;
    while (cur_len > 1 && cur[cur_len - 1] == '/') {
        cur[--cur_len] = '\0';
    }

    const char *p = rel_path;
    while (*p) {
        const char *slash = strchr(p, '/');
        size_t seg_len = slash ? (size_t)(slash - p) : strlen(p);
        if (seg_len == 0) return -1;
        if (cur_len + 1u + seg_len >= sizeof(cur)) return -1;
        cur[cur_len] = '/';
        memcpy(cur + cur_len + 1u, p, seg_len);
        cur_len += 1u + seg_len;
        cur[cur_len] = '\0';

        struct stat st;
        if (lstat(cur, &st) == 0) {
            if (!S_ISDIR(st.st_mode)) return -1;
        } else {
            if (mkdir(cur, 0777) != 0) {
                if (errno != EEXIST || lstat(cur, &st) != 0 || !S_ISDIR(st.st_mode)) {
                    return -1;
                }
            }
            (void)chmod(cur, 0777);
        }

        if (!slash) break;
        p = slash + 1;
    }
    return 0;
}

static FILE *open_file_nofollow(const char *path, mode_t mode) {
    int flags = O_WRONLY | O_CREAT | O_TRUNC;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    int fd = open(path, flags, mode);
    if (fd < 0) return NULL;
    FILE *fp = fdopen(fd, "wb");
    if (!fp) {
        close(fd);
        (void)unlink(path);
        return NULL;
    }
    return fp;
}

static int has_meta_line_break(const char *s) {
    if (!s) return 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p == '\n' || *p == '\r') return 1;
    }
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

    /* Validate every path segment against ".", "..", empty segments ("//"),
     * and excessive nesting depth so remove_tree_safe() can always clean up. */
    size_t depth = 0;
    const char *seg = name;
    while (*seg) {
        if (++depth > ZIP_MAX_PATH_DEPTH) return -1;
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

    if (prc != 0 || dest_len != (unsigned long)uncomp_size ||
        src_len != (unsigned long)comp_size) {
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

    int open_flags = O_RDONLY;
#ifdef O_NOFOLLOW
    open_flags |= O_NOFOLLOW;
#endif
#ifdef O_CLOEXEC
    open_flags |= O_CLOEXEC;
#endif
    int zfd = open(zip_path, open_flags);
    if (zfd < 0) {
        set_err(err_buf, err_cap, "Unable to open ZIP archive");
        return -1;
    }
    struct stat zst;
    if (fstat(zfd, &zst) != 0 || !S_ISREG(zst.st_mode)) {
        close(zfd);
        set_err(err_buf, err_cap, "ZIP archive is not a regular file");
        return -1;
    }
    FILE *zf = fdopen(zfd, "rb");
    if (!zf) {
        close(zfd);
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

    if (ensure_base_dir_777(dest_dir) != 0) {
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
        /* Reject Unix symlinks and special files (FIFO, char/block devices, sockets). */
        uint32_t unix_type = (ext_attr >> 16) & 0170000u;
        if (unix_type == 0120000u) {
            set_err(err_buf, err_cap, "ZIP archive contains disallowed symlink");
            rc = -1;
            break;
        }
        if (unix_type != 0u && unix_type != 0100000u && unix_type != 0040000u) {
            set_err(err_buf, err_cap, "ZIP archive contains disallowed special file");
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
        if (unix_type == 0040000u && !is_dir) {
            set_err(err_buf, err_cap, "ZIP directory entry missing trailing slash");
            rc = -1;
            break;
        }

        char out_path[512];
        int pn = snprintf(out_path, sizeof(out_path), "%s/%s", dest_dir, rel);
        if (pn <= 0 || (size_t)pn >= sizeof(out_path)) {
            set_err(err_buf, err_cap, "Extracted path too long");
            rc = -1;
            break;
        }

        if (is_dir) {
            if (mkdir_rel_777(dest_dir, rel) != 0) {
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
        if (method == 0u && comp_size != uncomp_size) {
            set_err(err_buf, err_cap, "Stored ZIP entry size mismatch");
            rc = -1;
            break;
        }
        if (uncomp_size > ZIP_MAX_ENTRY_UNCOMP ||
            comp_size > ZIP_MAX_ENTRY_UNCOMP + 65536u ||
            total_uncomp + (uint64_t)uncomp_size > ZIP_MAX_TOTAL_UNCOMP) {
            set_err(err_buf, err_cap, "ZIP uncompressed size exceeds safety cap");
            rc = -1;
            break;
        }
        total_uncomp += (uint64_t)uncomp_size;

        /* Ensure parent directory exists with 0777 permissions (lstat-checked
         * strictly within dest_dir so symlinks cannot be traversed). */
        char *rel_slash = strrchr(rel, '/');
        if (rel_slash && rel_slash != rel) {
            *rel_slash = '\0';
            int mk_rc = mkdir_rel_777(dest_dir, rel);
            *rel_slash = '/';
            if (mk_rc != 0) {
                set_err(err_buf, err_cap, "Failed creating parent directory for extracted file");
                rc = -1;
                break;
            }
        }

        struct stat existing_st;
        if (lstat(out_path, &existing_st) == 0 && !S_ISREG(existing_st.st_mode)) {
            set_err(err_buf, err_cap, "Refusing to overwrite non-regular entry during extraction");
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
        if ((rd_u16(lfh + 6) & 1u) != 0u) {
            set_err(err_buf, err_cap, "Encrypted ZIP entries are not supported");
            rc = -1;
            break;
        }
        if (rd_u16(lfh + 8) != method) {
            set_err(err_buf, err_cap, "ZIP local header compression method mismatch");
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

        FILE *out_fp = open_file_nofollow(out_path, 0777);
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

    if (ensure_base_dir_777(homebrew_root) != 0) {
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

    if (remove_tree_safe(staging_dir, 0) != 0) {
        set_err(err_buf, err_cap, "Failed clearing previous staging directory");
        return -1;
    }

    if (manager_zip_extract_to_dir(zip_path, staging_dir, p->zip_root, err_buf, err_cap) != 0) {
        (void)remove_tree_safe(staging_dir, 0);
        return -1;
    }

    /* Verify required native PS5 homebrew files exist inside staging. */
    char check_path[384];
    struct stat st;
    int cn = snprintf(check_path, sizeof(check_path), "%s/eboot.bin", staging_dir);
    if (cn <= 0 || (size_t)cn >= sizeof(check_path) ||
        lstat(check_path, &st) != 0 || !S_ISREG(st.st_mode)) {
        (void)remove_tree_safe(staging_dir, 0);
        set_err(err_buf, err_cap, "Extracted archive missing eboot.bin");
        return -1;
    }
    cn = snprintf(check_path, sizeof(check_path), "%s/sce_sys/param.json", staging_dir);
    if (cn <= 0 || (size_t)cn >= sizeof(check_path) ||
        lstat(check_path, &st) != 0 || !S_ISREG(st.st_mode)) {
        (void)remove_tree_safe(staging_dir, 0);
        set_err(err_buf, err_cap, "Extracted archive missing sce_sys/param.json");
        return -1;
    }

    /* Write nano_meta.txt into staging before atomic swap so installed_scan
     * immediately sees canonical metadata. */
    if (has_meta_line_break(p->id) || has_meta_line_break(version) ||
        has_meta_line_break(p->title_id) || has_meta_line_break(p->app_name) ||
        has_meta_line_break(p->repo) || has_meta_line_break(p->sha256)) {
        (void)remove_tree_safe(staging_dir, 0);
        set_err(err_buf, err_cap, "Package metadata contains invalid control characters");
        return -1;
    }
    char meta_path[384];
    cn = snprintf(meta_path, sizeof(meta_path), "%s/sce_sys/nano_meta.txt", staging_dir);
    if (cn <= 0 || (size_t)cn >= sizeof(meta_path)) {
        (void)remove_tree_safe(staging_dir, 0);
        set_err(err_buf, err_cap, "Metadata path too long");
        return -1;
    }
    FILE *mf = open_file_nofollow(meta_path, 0644);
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
    int mio_err = (mrc < 0 || ferror(mf) != 0);
    if (fflush(mf) != 0) mio_err = 1;
    if (!mio_err && fsync(fileno(mf)) != 0 &&
        errno != EINVAL && errno != ENOTSUP && errno != EROFS) mio_err = 1;
    if (fclose(mf) != 0) mio_err = 1;
    if (mio_err) {
        (void)remove_tree_safe(staging_dir, 0);
        set_err(err_buf, err_cap, "Failed finalizing package metadata");
        return -1;
    }
    (void)chmod(meta_path, 0777);
    (void)chmod(staging_dir, 0777);

    /* Atomically swap staging_dir into final_dir, keeping backup until success. */
    int had_existing = (lstat(final_dir, &st) == 0);
    if (had_existing) {
        if (remove_tree_safe(backup_dir, 0) != 0) {
            (void)remove_tree_safe(staging_dir, 0);
            set_err(err_buf, err_cap, "Failed clearing previous backup directory");
            return -1;
        }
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

    /* Always reclaim any backup_dir (including an orphan left by a prior crash). */
    (void)remove_tree_safe(backup_dir, 0);
    (void)chmod(final_dir, 0777);
    return 0;
}

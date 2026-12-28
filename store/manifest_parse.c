// SPDX-License-Identifier: GPL-3.0-or-later
/* Strict, allocation-free JSON parser for PS5 Nano Store manifest.json and
 * small HTTP API request payloads. */

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "manifest_parse.h"

typedef struct {
    const char *p;
    const char *end;
} JsonCursor;

static void skip_ws(JsonCursor *c) {
    while (c->p < c->end && (*c->p == ' ' || *c->p == '\t' || *c->p == '\r' || *c->p == '\n')) {
        c->p++;
    }
}

static int parse_hex4(const char *s, unsigned int *out) {
    unsigned int v = 0;
    for (int i = 0; i < 4; i++) {
        char ch = s[i];
        v <<= 4;
        if (ch >= '0' && ch <= '9') v |= (unsigned int)(ch - '0');
        else if (ch >= 'a' && ch <= 'f') v |= (unsigned int)(ch - 'a' + 10);
        else if (ch >= 'A' && ch <= 'F') v |= (unsigned int)(ch - 'A' + 10);
        else return -1;
    }
    *out = v;
    return 0;
}

static int parse_string_impl(JsonCursor *c, char *out, size_t out_cap, int allow_truncate) {
    skip_ws(c);
    if (c->p >= c->end || *c->p != '"') return -1;
    c->p++;

    size_t len = 0;
    int truncated = 0;
    while (c->p < c->end) {
        unsigned char ch = (unsigned char)*c->p++;
        if (ch == '"') {
            if (out && out_cap > 0) out[len] = '\0';
            return 0;
        }
        if (ch < 0x20u) return -1;
        if (ch == '\\') {
            if (c->p >= c->end) return -1;
            char esc = *c->p++;
            char decoded = 0;
            switch (esc) {
                case '"':  decoded = '"'; break;
                case '\\': decoded = '\\'; break;
                case '/':  decoded = '/'; break;
                case 'b':  decoded = '\b'; break;
                case 'f':  decoded = '\f'; break;
                case 'n':  decoded = '\n'; break;
                case 'r':  decoded = '\r'; break;
                case 't':  decoded = '\t'; break;
                case 'u': {
                    if (c->end - c->p < 4) return -1;
                    unsigned int cp = 0;
                    if (parse_hex4(c->p, &cp) != 0) return -1;
                    c->p += 4;
                    if (cp == 0u) return -1; /* Disallow embedded NUL */
                    if (cp >= 0xDC00u && cp <= 0xDFFFu) return -1; /* Lone low surrogate */
                    if (cp >= 0xD800u && cp <= 0xDBFFu) {
                        /* Decode UTF-16 surrogate pair into scalar Unicode codepoint. */
                        if (c->end - c->p < 6 || c->p[0] != '\\' || c->p[1] != 'u') return -1;
                        unsigned int low = 0;
                        if (parse_hex4(c->p + 2, &low) != 0) return -1;
                        if (low < 0xDC00u || low > 0xDFFFu) return -1;
                        c->p += 6;
                        cp = 0x10000u + (((cp - 0xD800u) << 10) | (low - 0xDC00u));
                    }
                    if (cp < 0x80u) {
                        decoded = (char)cp;
                    } else if (cp < 0x800u) {
                        if (out && !truncated) {
                            if (len + 2 < out_cap) {
                                out[len++] = (char)(0xC0u | (cp >> 6));
                                out[len++] = (char)(0x80u | (cp & 0x3Fu));
                            } else if (!allow_truncate) {
                                return -1;
                            } else {
                                truncated = 1;
                            }
                        }
                        continue;
                    } else if (cp < 0x10000u) {
                        if (out && !truncated) {
                            if (len + 3 < out_cap) {
                                out[len++] = (char)(0xE0u | (cp >> 12));
                                out[len++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
                                out[len++] = (char)(0x80u | (cp & 0x3Fu));
                            } else if (!allow_truncate) {
                                return -1;
                            } else {
                                truncated = 1;
                            }
                        }
                        continue;
                    } else {
                        if (out && !truncated) {
                            if (len + 4 < out_cap) {
                                out[len++] = (char)(0xF0u | (cp >> 18));
                                out[len++] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
                                out[len++] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
                                out[len++] = (char)(0x80u | (cp & 0x3Fu));
                            } else if (!allow_truncate) {
                                return -1;
                            } else {
                                truncated = 1;
                            }
                        }
                        continue;
                    }
                    break;
                }
                default:
                    return -1;
            }
            if (out && !truncated) {
                if (len + 1 < out_cap) out[len++] = decoded;
                else if (!allow_truncate) return -1;
                else truncated = 1;
            }
        } else if (ch >= 0x80u) {
            /* Keep raw multi-byte UTF-8 sequences intact on buffer truncation. */
            size_t seq_len = 1u;
            if ((ch & 0xE0u) == 0xC0u) seq_len = 2u;
            else if ((ch & 0xF0u) == 0xE0u) seq_len = 3u;
            else if ((ch & 0xF8u) == 0xF0u) seq_len = 4u;
            unsigned char seq[4];
            seq[0] = ch;
            size_t got = 1u;
            while (got < seq_len && c->p < c->end && ((unsigned char)*c->p & 0xC0u) == 0x80u) {
                seq[got++] = (unsigned char)*c->p++;
            }
            if (out && !truncated) {
                if (len + got < out_cap) {
                    memcpy(out + len, seq, got);
                    len += got;
                } else if (!allow_truncate) {
                    return -1;
                } else {
                    truncated = 1;
                }
            }
        } else {
            if (out && !truncated) {
                if (len + 1 < out_cap) out[len++] = (char)ch;
                else if (!allow_truncate) return -1;
                else truncated = 1;
            }
        }
    }
    return -1;
}

static int parse_string(JsonCursor *c, char *out, size_t out_cap) {
    return parse_string_impl(c, out, out_cap, 1);
}

static int parse_string_exact(JsonCursor *c, char *out, size_t out_cap) {
    return parse_string_impl(c, out, out_cap, 0);
}

static int parse_uint64(JsonCursor *c, uint64_t *out) {
    skip_ws(c);
    if (c->p >= c->end || !isdigit((unsigned char)*c->p)) return -1;
    uint64_t val = 0;
    while (c->p < c->end && isdigit((unsigned char)*c->p)) {
        uint64_t d = (uint64_t)(*c->p - '0');
        if (val > (UINT64_MAX - d) / 10u) return -1;
        val = val * 10u + d;
        c->p++;
    }
    *out = val;
    return 0;
}

static int parse_bool(JsonCursor *c, int *out) {
    skip_ws(c);
    if (c->end - c->p >= 4 && memcmp(c->p, "true", 4) == 0) {
        c->p += 4;
        *out = 1;
        return 0;
    }
    if (c->end - c->p >= 5 && memcmp(c->p, "false", 5) == 0) {
        c->p += 5;
        *out = 0;
        return 0;
    }
    return -1;
}

static int skip_value(JsonCursor *c, int depth) {
    if (depth > 16) return -1;
    skip_ws(c);
    if (c->p >= c->end) return -1;
    char ch = *c->p;

    if (ch == '"') {
        return parse_string(c, NULL, 0);
    }
    if (ch == '{') {
        c->p++;
        skip_ws(c);
        if (c->p < c->end && *c->p == '}') { c->p++; return 0; }
        for (;;) {
            if (parse_string(c, NULL, 0) != 0) return -1;
            skip_ws(c);
            if (c->p >= c->end || *c->p != ':') return -1;
            c->p++;
            if (skip_value(c, depth + 1) != 0) return -1;
            skip_ws(c);
            if (c->p >= c->end) return -1;
            if (*c->p == ',') { c->p++; continue; }
            if (*c->p == '}') { c->p++; return 0; }
            return -1;
        }
    }
    if (ch == '[') {
        c->p++;
        skip_ws(c);
        if (c->p < c->end && *c->p == ']') { c->p++; return 0; }
        for (;;) {
            if (skip_value(c, depth + 1) != 0) return -1;
            skip_ws(c);
            if (c->p >= c->end) return -1;
            if (*c->p == ',') { c->p++; continue; }
            if (*c->p == ']') { c->p++; return 0; }
            return -1;
        }
    }
    if (ch == '-' || isdigit((unsigned char)ch)) {
        if (*c->p == '-') c->p++;
        if (c->p >= c->end || !isdigit((unsigned char)*c->p)) return -1;
        while (c->p < c->end && isdigit((unsigned char)*c->p)) c->p++;
        if (c->p < c->end && *c->p == '.') {
            c->p++;
            if (c->p >= c->end || !isdigit((unsigned char)*c->p)) return -1;
            while (c->p < c->end && isdigit((unsigned char)*c->p)) c->p++;
        }
        if (c->p < c->end && (*c->p == 'e' || *c->p == 'E')) {
            c->p++;
            if (c->p < c->end && (*c->p == '+' || *c->p == '-')) c->p++;
            if (c->p >= c->end || !isdigit((unsigned char)*c->p)) return -1;
            while (c->p < c->end && isdigit((unsigned char)*c->p)) c->p++;
        }
        return 0;
    }
    if (c->end - c->p >= 4 && memcmp(c->p, "true", 4) == 0) { c->p += 4; return 0; }
    if (c->end - c->p >= 5 && memcmp(c->p, "false", 5) == 0) { c->p += 5; return 0; }
    if (c->end - c->p >= 4 && memcmp(c->p, "null", 4) == 0) { c->p += 4; return 0; }
    return -1;
}

static int has_control_chars(const char *s) {
    if (!s) return 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p < 0x20u || *p == 0x7Fu) return 1;
    }
    return 0;
}

static int valid_slug(const char *s, size_t max_len) {
    size_t len = strlen(s);
    if (len == 0 || len > max_len) return 0;
    for (size_t i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)s[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_')) {
            return 0;
        }
    }
    return 1;
}

static int valid_title_id(const char *s) {
    if (strlen(s) != 9) return 0;
    for (int i = 0; i < 9; i++) {
        unsigned char ch = (unsigned char)s[i];
        if (!((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9'))) return 0;
    }
    if (strncmp(s, "NPXS", 4) == 0) return 0;
    if (strcmp(s, "WKAL00001") == 0 || strcmp(s, "WKRL00001") == 0) return 0;
    return 1;
}

static int valid_sha256_hex(char *s) {
    if (strlen(s) != 64) return 0;
    for (int i = 0; i < 64; i++) {
        char ch = s[i];
        if (ch >= 'A' && ch <= 'F') {
            s[i] = (char)(ch - 'A' + 'a');
        } else if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f'))) {
            return 0;
        }
    }
    return 1;
}

static int valid_elf_filename(const char *s) {
    size_t len = strlen(s);
    if (len < 5 || len >= 128) return 0;
    if (strcmp(s + len - 4, ".elf") != 0) return 0;
    if (strstr(s, "..") != NULL) return 0;
    for (size_t i = 0; i < len; i++) {
        char ch = s[i];
        if (ch == '/' || ch == '\\' || (unsigned char)ch < 0x20u) return 0;
    }
    return 1;
}

static int valid_zip_filename(const char *s) {
    size_t len = strlen(s);
    if (len < 5 || len >= 128) return 0;
    if (strcmp(s + len - 4, ".zip") != 0) return 0;
    if (strstr(s, "..") != NULL) return 0;
    for (size_t i = 0; i < len; i++) {
        char ch = s[i];
        if (ch == '/' || ch == '\\' || (unsigned char)ch < 0x20u) return 0;
    }
    return 1;
}

static int valid_repo_slug(const char *s) {
    const char *slash = strchr(s, '/');
    if (!slash || slash == s || slash[1] == '\0') return 0;
    if (strchr(slash + 1, '/') != NULL) return 0;
    if (strstr(s, "..") != NULL) return 0;
    if ((slash - s == 1 && s[0] == '.') || strcmp(slash + 1, ".") == 0) return 0;
    for (const char *p = s; *p; p++) {
        unsigned char ch = (unsigned char)*p;
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
              (ch >= '0' && ch <= '9') || ch == '_' || ch == '.' || ch == '-' || ch == '/')) {
            return 0;
        }
    }
    return 1;
}

static int valid_zip_root(const char *s) {
    if (!s || s[0] == '\0') return 1;
    if (strcmp(s, ".") == 0 || strcmp(s, "..") == 0) return 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p < 0x20u || *p == '/' || *p == '\\') return 0;
    }
    return 1;
}

static int valid_download_url_chars(const char *url) {
    if (!url || url[0] == '\0') return 0;
    if (strstr(url, "..") != NULL) return 0;
    for (const unsigned char *p = (const unsigned char *)url; *p; p++) {
        if (*p <= 0x20u || *p >= 0x7Fu || *p == '?' || *p == '#' || *p == '\\') {
            return 0;
        }
    }
    return 1;
}

static void set_err(char *buf, size_t cap, const char *msg) {
    if (buf && cap > 0) snprintf(buf, cap, "%s", msg);
}

static int parse_profile_obj(JsonCursor *c,
                             const char *allowed_url_prefix,
                             ManagerProfile *p,
                             char *err_buf,
                             size_t err_cap) {
    memset(p, 0, sizeof(*p));
    skip_ws(c);
    if (c->p >= c->end || *c->p != '{') {
        set_err(err_buf, err_cap, "Expected profile object");
        return -1;
    }
    c->p++;
    skip_ws(c);
    if (c->p < c->end && *c->p == '}') {
        c->p++;
        set_err(err_buf, err_cap, "Empty profile object");
        return -1;
    }

    for (;;) {
        char key[48];
        if (parse_string_exact(c, key, sizeof(key)) != 0) {
            set_err(err_buf, err_cap, "Malformed key in profile");
            return -1;
        }
        skip_ws(c);
        if (c->p >= c->end || *c->p != ':') {
            set_err(err_buf, err_cap, "Expected ':' in profile");
            return -1;
        }
        c->p++;

        int rc = 0;
        if (strcmp(key, "id") == 0) {
            rc = parse_string_exact(c, p->id, sizeof(p->id));
        } else if (strcmp(key, "variant_of") == 0) {
            rc = parse_string_exact(c, p->variant_of, sizeof(p->variant_of));
        } else if (strcmp(key, "app_name") == 0) {
            rc = parse_string(c, p->app_name, sizeof(p->app_name));
        } else if (strcmp(key, "author") == 0) {
            rc = parse_string(c, p->author, sizeof(p->author));
        } else if (strcmp(key, "title_id") == 0) {
            rc = parse_string_exact(c, p->title_id, sizeof(p->title_id));
        } else if (strcmp(key, "port") == 0) {
            uint64_t v = 0;
            rc = parse_uint64(c, &v);
            if (rc == 0) p->port = (v <= 65535u) ? (int)v : 0;
        } else if (strcmp(key, "thread_name") == 0) {
            rc = parse_string_exact(c, p->thread_name, sizeof(p->thread_name));
        } else if (strcmp(key, "placement") == 0) {
            rc = parse_string_exact(c, p->placement, sizeof(p->placement));
        } else if (strcmp(key, "hide_after_launch") == 0) {
            rc = parse_bool(c, &p->hide_after_launch);
        } else if (strcmp(key, "summary") == 0) {
            rc = parse_string(c, p->summary, sizeof(p->summary));
        } else if (strcmp(key, "elf") == 0) {
            rc = parse_string_exact(c, p->elf, sizeof(p->elf));
        } else if (strcmp(key, "sha256") == 0) {
            rc = parse_string_exact(c, p->sha256, sizeof(p->sha256));
        } else if (strcmp(key, "size") == 0) {
            uint64_t v = 0;
            rc = parse_uint64(c, &v);
            if (rc == 0) p->size = (v <= MANAGER_MAX_ELF_SIZE) ? (size_t)v : 0;
        } else if (strcmp(key, "url") == 0) {
            rc = parse_string_exact(c, p->url, sizeof(p->url));
        } else if (strcmp(key, "version") == 0) {
            rc = parse_string_exact(c, p->version, sizeof(p->version));
        } else if (strcmp(key, "tag") == 0) {
            rc = parse_string_exact(c, p->tag, sizeof(p->tag));
        } else if (strcmp(key, "repo") == 0) {
            rc = parse_string_exact(c, p->repo, sizeof(p->repo));
        } else {
            rc = skip_value(c, 0);
        }
        if (rc != 0) {
            set_err(err_buf, err_cap, "Invalid field value in profile");
            return -1;
        }

        skip_ws(c);
        if (c->p >= c->end) return -1;
        if (*c->p == ',') { c->p++; continue; }
        if (*c->p == '}') { c->p++; break; }
        set_err(err_buf, err_cap, "Expected ',' or '}' in profile");
        return -1;
    }

    if (!valid_slug(p->id, 32)) {
        set_err(err_buf, err_cap, "Invalid profile id in manifest");
        return -1;
    }
    if (p->variant_of[0] != '\0' && !valid_slug(p->variant_of, 32)) {
        set_err(err_buf, err_cap, "Invalid variant_of in manifest");
        return -1;
    }
    if (p->app_name[0] == '\0' || has_control_chars(p->app_name) ||
        has_control_chars(p->author) || has_control_chars(p->summary) ||
        has_control_chars(p->version) || has_control_chars(p->tag)) {
        set_err(err_buf, err_cap, "Missing or invalid text field in manifest profile");
        return -1;
    }
    if (!valid_title_id(p->title_id)) {
        set_err(err_buf, err_cap, "Invalid or reserved title_id in manifest");
        return -1;
    }
    if (p->port < 1024 || p->port > 65535 ||
        p->port == 18180 || p->port == 18181 || p->port == MANAGER_PORT) {
        set_err(err_buf, err_cap, "Invalid or reserved port in manifest");
        return -1;
    }
    if (p->repo[0] != '\0' && !valid_repo_slug(p->repo)) {
        set_err(err_buf, err_cap, "Invalid repo in manifest");
        return -1;
    }
    if (!valid_elf_filename(p->elf)) {
        set_err(err_buf, err_cap, "Invalid elf filename in manifest");
        return -1;
    }
    if (!valid_sha256_hex(p->sha256)) {
        set_err(err_buf, err_cap, "Invalid sha256 in manifest");
        return -1;
    }
    if (p->size == 0 || p->size > MANAGER_MAX_ELF_SIZE) {
        set_err(err_buf, err_cap, "Invalid ELF size in manifest");
        return -1;
    }
    if (!valid_download_url_chars(p->url)) {
        set_err(err_buf, err_cap, "Profile download URL contains disallowed characters");
        return -1;
    }
    if (allowed_url_prefix && allowed_url_prefix[0] != '\0') {
        size_t plen = strlen(allowed_url_prefix);
        size_t ulen = strlen(p->url);
        size_t elen = strlen(p->elf);
        if (strncmp(p->url, allowed_url_prefix, plen) != 0 ||
            ulen <= plen + elen + 1u ||
            p->url[ulen - elen - 1u] != '/' ||
            strcmp(p->url + ulen - elen, p->elf) != 0 ||
            memchr(p->url + plen, '/', ulen - elen - 1u - plen) != NULL) {
            set_err(err_buf, err_cap, "Profile download URL rejected by allow-list");
            return -1;
        }
    } else if (strncmp(p->url, "https://", 8) != 0) {
        set_err(err_buf, err_cap, "Profile download URL must use HTTPS");
        return -1;
    }
    if (p->placement[0] == '\0') {
        snprintf(p->placement, sizeof(p->placement), "media");
    }
    p->kind = MANAGER_KIND_SHORTCUT;
    return 0;
}

static int parse_package_obj(JsonCursor *c,
                             ManagerProfile *p,
                             char *err_buf,
                             size_t err_cap) {
    memset(p, 0, sizeof(*p));
    skip_ws(c);
    if (c->p >= c->end || *c->p != '{') {
        set_err(err_buf, err_cap, "Expected package object");
        return -1;
    }
    c->p++;
    skip_ws(c);
    if (c->p < c->end && *c->p == '}') {
        c->p++;
        set_err(err_buf, err_cap, "Empty package object");
        return -1;
    }

    char kind_str[32] = "";
    int has_zip_root = 0;

    for (;;) {
        char key[48];
        if (parse_string_exact(c, key, sizeof(key)) != 0) {
            set_err(err_buf, err_cap, "Malformed key in package");
            return -1;
        }
        skip_ws(c);
        if (c->p >= c->end || *c->p != ':') {
            set_err(err_buf, err_cap, "Expected ':' in package");
            return -1;
        }
        c->p++;

        int rc = 0;
        if (strcmp(key, "id") == 0) {
            rc = parse_string_exact(c, p->id, sizeof(p->id));
        } else if (strcmp(key, "kind") == 0) {
            rc = parse_string_exact(c, kind_str, sizeof(kind_str));
        } else if (strcmp(key, "app_name") == 0) {
            rc = parse_string(c, p->app_name, sizeof(p->app_name));
        } else if (strcmp(key, "author") == 0) {
            rc = parse_string(c, p->author, sizeof(p->author));
        } else if (strcmp(key, "title_id") == 0) {
            rc = parse_string_exact(c, p->title_id, sizeof(p->title_id));
        } else if (strcmp(key, "placement") == 0) {
            rc = parse_string_exact(c, p->placement, sizeof(p->placement));
        } else if (strcmp(key, "summary") == 0) {
            rc = parse_string(c, p->summary, sizeof(p->summary));
        } else if (strcmp(key, "asset") == 0) {
            rc = parse_string_exact(c, p->elf, sizeof(p->elf));
        } else if (strcmp(key, "sha256") == 0) {
            rc = parse_string_exact(c, p->sha256, sizeof(p->sha256));
        } else if (strcmp(key, "size") == 0) {
            uint64_t v = 0;
            rc = parse_uint64(c, &v);
            if (rc == 0) p->size = (v <= MANAGER_MAX_ZIP_SIZE) ? (size_t)v : 0;
        } else if (strcmp(key, "url") == 0) {
            rc = parse_string_exact(c, p->url, sizeof(p->url));
        } else if (strcmp(key, "install_dir") == 0) {
            rc = parse_string_exact(c, p->install_dir, sizeof(p->install_dir));
        } else if (strcmp(key, "zip_root") == 0) {
            has_zip_root = 1;
            rc = parse_string_exact(c, p->zip_root, sizeof(p->zip_root));
        } else if (strcmp(key, "version") == 0) {
            rc = parse_string_exact(c, p->version, sizeof(p->version));
        } else if (strcmp(key, "tag") == 0) {
            rc = parse_string_exact(c, p->tag, sizeof(p->tag));
        } else if (strcmp(key, "repo") == 0) {
            rc = parse_string_exact(c, p->repo, sizeof(p->repo));
        } else {
            rc = skip_value(c, 0);
        }
        if (rc != 0) {
            set_err(err_buf, err_cap, "Invalid field value in package");
            return -1;
        }

        skip_ws(c);
        if (c->p >= c->end) return -1;
        if (*c->p == ',') { c->p++; continue; }
        if (*c->p == '}') { c->p++; break; }
        set_err(err_buf, err_cap, "Expected ',' or '}' in package");
        return -1;
    }

    if (strcmp(kind_str, "homebrew_zip") != 0) {
        set_err(err_buf, err_cap, "Unsupported package kind in manifest");
        return -1;
    }
    if (!valid_slug(p->id, 32)) {
        set_err(err_buf, err_cap, "Invalid package id in manifest");
        return -1;
    }
    if (p->app_name[0] == '\0' || has_control_chars(p->app_name) ||
        has_control_chars(p->author) || has_control_chars(p->summary) ||
        has_control_chars(p->version) || has_control_chars(p->tag)) {
        set_err(err_buf, err_cap, "Missing or invalid text field in manifest package");
        return -1;
    }
    if (!valid_title_id(p->title_id) ||
        strncmp(p->title_id, "NPXS", 4) == 0 ||
        strcmp(p->title_id, "WKKS00001") == 0 ||
        strcmp(p->title_id, "WKMG00001") == 0) {
        set_err(err_buf, err_cap, "Invalid or reserved title_id in package");
        return -1;
    }
    if (!valid_repo_slug(p->repo)) {
        set_err(err_buf, err_cap, "Invalid repo in package");
        return -1;
    }
    if (!valid_zip_filename(p->elf)) {
        set_err(err_buf, err_cap, "Invalid asset filename in package");
        return -1;
    }
    if (!valid_sha256_hex(p->sha256)) {
        set_err(err_buf, err_cap, "Invalid sha256 in package");
        return -1;
    }
    if (p->size == 0 || p->size > MANAGER_MAX_ZIP_SIZE) {
        set_err(err_buf, err_cap, "Invalid package size in manifest");
        return -1;
    }

    char expected_prefix[160];
    snprintf(expected_prefix, sizeof(expected_prefix),
             "https://github.com/%s/releases/download/", p->repo);
    size_t plen = strlen(expected_prefix);
    size_t ulen = strlen(p->url);
    size_t alen = strlen(p->elf);
    if (!valid_download_url_chars(p->url) ||
        strncmp(p->url, expected_prefix, plen) != 0 ||
        ulen <= plen + alen + 1 ||
        p->url[ulen - alen - 1] != '/' ||
        strcmp(p->url + ulen - alen, p->elf) != 0 ||
        memchr(p->url + plen, '/', ulen - alen - 1 - plen) != NULL) {
        set_err(err_buf, err_cap, "Package download URL rejected by GitHub release policy");
        return -1;
    }

    char expected_dir[160];
    snprintf(expected_dir, sizeof(expected_dir), "%s/%s", MANAGER_HOMEBREW_ROOT, p->title_id);
    if (p->install_dir[0] == '\0') {
        snprintf(p->install_dir, sizeof(p->install_dir), "%s", expected_dir);
    } else if (strcmp(p->install_dir, expected_dir) != 0) {
        set_err(err_buf, err_cap, "Package install_dir rejected by sandbox policy");
        return -1;
    }

    if (!has_zip_root) {
        memcpy(p->zip_root, p->title_id, 10);
    } else if (!valid_zip_root(p->zip_root)) {
        set_err(err_buf, err_cap, "Invalid zip_root in package");
        return -1;
    }

    if (p->placement[0] == '\0') {
        snprintf(p->placement, sizeof(p->placement), "games");
    }
    p->kind = MANAGER_KIND_HOMEBREW_ZIP;
    p->port = 0;
    return 0;
}

int manager_manifest_parse(const char *json,
                           size_t json_len,
                           const char *allowed_url_prefix,
                           ManagerManifest *out,
                           char *err_buf,
                           size_t err_cap) {
    if (!json || json_len == 0 || !out) {
        set_err(err_buf, err_cap, "Empty manifest");
        return -1;
    }
    memset(out, 0, sizeof(*out));
    JsonCursor c = { json, json + json_len };

    skip_ws(&c);
    if (c.p >= c.end || *c.p != '{') {
        set_err(err_buf, err_cap, "Manifest is not a JSON object");
        return -1;
    }
    c.p++;
    skip_ws(&c);
    if (c.p < c.end && *c.p == '}') {
        set_err(err_buf, err_cap, "Manifest is empty");
        return -1;
    }

    for (;;) {
        char key[48];
        if (parse_string_exact(&c, key, sizeof(key)) != 0) {
            set_err(err_buf, err_cap, "Malformed key in manifest");
            return -1;
        }
        skip_ws(&c);
        if (c.p >= c.end || *c.p != ':') {
            set_err(err_buf, err_cap, "Expected ':' in manifest");
            return -1;
        }
        c.p++;

        int rc = 0;
        if (strcmp(key, "schema") == 0) {
            uint64_t v = 0;
            rc = parse_uint64(&c, &v);
            if (rc == 0) out->schema = (v <= 1000u) ? (int)v : -1;
        } else if (strcmp(key, "version") == 0) {
            rc = parse_string_exact(&c, out->version, sizeof(out->version));
        } else if (strcmp(key, "tag") == 0) {
            rc = parse_string_exact(&c, out->tag, sizeof(out->tag));
        } else if (strcmp(key, "repo") == 0) {
            rc = parse_string_exact(&c, out->repo, sizeof(out->repo));
        } else if (strcmp(key, "generated_at") == 0) {
            rc = parse_string_exact(&c, out->generated_at, sizeof(out->generated_at));
        } else if (strcmp(key, "profiles") == 0) {
            skip_ws(&c);
            if (c.p >= c.end || *c.p != '[') {
                set_err(err_buf, err_cap, "'profiles' must be an array");
                return -1;
            }
            c.p++;
            skip_ws(&c);
            if (c.p < c.end && *c.p == ']') {
                c.p++;
            } else {
                for (;;) {
                    if (out->profile_count >= MANAGER_MAX_PROFILES) {
                        set_err(err_buf, err_cap, "Manifest exceeds max profile count");
                        return -1;
                    }
                    if (parse_profile_obj(&c, allowed_url_prefix,
                                          &out->profiles[out->profile_count],
                                          err_buf, err_cap) != 0) {
                        return -1;
                    }
                    out->profile_count++;
                    skip_ws(&c);
                    if (c.p >= c.end) return -1;
                    if (*c.p == ',') { c.p++; continue; }
                    if (*c.p == ']') { c.p++; break; }
                    set_err(err_buf, err_cap, "Expected ',' or ']' in profiles");
                    return -1;
                }
            }
        } else if (strcmp(key, "packages") == 0) {
            skip_ws(&c);
            if (c.p >= c.end || *c.p != '[') {
                set_err(err_buf, err_cap, "'packages' must be an array");
                return -1;
            }
            c.p++;
            skip_ws(&c);
            if (c.p < c.end && *c.p == ']') {
                c.p++;
            } else {
                for (;;) {
                    if (out->profile_count >= MANAGER_MAX_PROFILES) {
                        set_err(err_buf, err_cap, "Manifest exceeds max profile count");
                        return -1;
                    }
                    if (parse_package_obj(&c, &out->profiles[out->profile_count],
                                          err_buf, err_cap) != 0) {
                        return -1;
                    }
                    out->profile_count++;
                    skip_ws(&c);
                    if (c.p >= c.end) return -1;
                    if (*c.p == ',') { c.p++; continue; }
                    if (*c.p == ']') { c.p++; break; }
                    set_err(err_buf, err_cap, "Expected ',' or ']' in packages");
                    return -1;
                }
            }
        } else {
            rc = skip_value(&c, 0);
        }
        if (rc != 0) {
            set_err(err_buf, err_cap, "Malformed value in manifest");
            return -1;
        }

        skip_ws(&c);
        if (c.p >= c.end) return -1;
        if (*c.p == ',') { c.p++; continue; }
        if (*c.p == '}') { c.p++; break; }
        set_err(err_buf, err_cap, "Expected ',' or '}' in manifest");
        return -1;
    }

    skip_ws(&c);
    if (c.p != c.end) {
        set_err(err_buf, err_cap, "Trailing data after manifest JSON");
        return -1;
    }

    if (out->schema != 1) {
        set_err(err_buf, err_cap, "Unsupported manifest schema");
        return -1;
    }
    if (out->version[0] == '\0' || out->tag[0] == '\0' ||
        has_control_chars(out->version) || has_control_chars(out->tag) ||
        has_control_chars(out->generated_at)) {
        set_err(err_buf, err_cap, "Manifest missing or invalid version/tag");
        return -1;
    }
    if (out->repo[0] != '\0' && !valid_repo_slug(out->repo)) {
        set_err(err_buf, err_cap, "Invalid top-level repo in manifest");
        return -1;
    }
    if (out->profile_count == 0) {
        set_err(err_buf, err_cap, "Manifest contains no profiles");
        return -1;
    }

    for (size_t i = 0; i < out->profile_count; i++) {
        ManagerProfile *p = &out->profiles[i];
        for (size_t j = 0; j < i; j++) {
            if (strcmp(out->profiles[j].id, p->id) == 0) {
                set_err(err_buf, err_cap, "Duplicate profile id in manifest");
                return -1;
            }
        }
        if (p->version[0] == '\0') {
            snprintf(p->version, sizeof(p->version), "%s", out->version);
        }
        if (p->tag[0] == '\0') {
            snprintf(p->tag, sizeof(p->tag), "%s", out->tag);
        }
        if (p->repo[0] == '\0') {
            snprintf(p->repo, sizeof(p->repo), "%s", out->repo);
        }
    }
    return 0;
}

static void append_unique_profiles(ManagerManifest *dst, const ManagerManifest *src) {
    if (!dst || !src) return;
    for (size_t i = 0; i < src->profile_count && dst->profile_count < MANAGER_MAX_PROFILES; i++) {
        const ManagerProfile *p = &src->profiles[i];
        int dup = 0;
        for (size_t j = 0; j < dst->profile_count; j++) {
            if (strcmp(dst->profiles[j].id, p->id) == 0) {
                dup = 1;
                break;
            }
        }
        if (!dup) {
            dst->profiles[dst->profile_count++] = *p;
        }
    }
}

int manager_manifest_merge(const ManagerManifest *jb,
                           const ManagerManifest *loader,
                           ManagerManifest *out) {
    if (!out || (!jb && !loader)) return -1;
    memset(out, 0, sizeof(*out));
    out->schema = 1;

    if (loader) {
        snprintf(out->version, sizeof(out->version), "%s", loader->version);
        snprintf(out->tag, sizeof(out->tag), "%s", loader->tag);
        snprintf(out->repo, sizeof(out->repo), "%s", loader->repo);
        snprintf(out->generated_at, sizeof(out->generated_at), "%s", loader->generated_at);
    } else if (jb) {
        snprintf(out->generated_at, sizeof(out->generated_at), "%s", jb->generated_at);
    }

    if (jb) {
        snprintf(out->jb_version, sizeof(out->jb_version), "%s", jb->version);
        snprintf(out->jb_tag, sizeof(out->jb_tag), "%s", jb->tag);
        snprintf(out->jb_repo, sizeof(out->jb_repo), "%s", jb->repo);
    }

    /* Nano JB variants appear first (Games tab), followed by Loader utility apps. */
    append_unique_profiles(out, jb);
    append_unique_profiles(out, loader);

    return out->profile_count > 0 ? 0 : -1;
}

int manager_parse_ids_request(const char *json,
                              size_t json_len,
                              char out_ids[][48],
                              size_t max_ids) {
    if (!json || json_len == 0 || !out_ids || max_ids == 0) return -1;
    JsonCursor c = { json, json + json_len };
    skip_ws(&c);
    if (c.p >= c.end || *c.p != '{') return -1;
    c.p++;
    skip_ws(&c);
    if (c.p < c.end && *c.p == '}') return -1;

    int found = 0;
    size_t count = 0;

    for (;;) {
        char key[32];
        if (parse_string_exact(&c, key, sizeof(key)) != 0) return -1;
        skip_ws(&c);
        if (c.p >= c.end || *c.p != ':') return -1;
        c.p++;

        if (strcmp(key, "ids") == 0) {
            found = 1;
            skip_ws(&c);
            if (c.p >= c.end || *c.p != '[') return -1;
            c.p++;
            skip_ws(&c);
            if (c.p < c.end && *c.p == ']') {
                c.p++;
            } else {
                for (;;) {
                    if (count >= max_ids) return -1;
                    if (parse_string_exact(&c, out_ids[count], 48) != 0) return -1;
                    if (!valid_slug(out_ids[count], 32)) return -1;
                    count++;
                    skip_ws(&c);
                    if (c.p >= c.end) return -1;
                    if (*c.p == ',') { c.p++; continue; }
                    if (*c.p == ']') { c.p++; break; }
                    return -1;
                }
            }
        } else {
            if (skip_value(&c, 0) != 0) return -1;
        }

        skip_ws(&c);
        if (c.p >= c.end) return -1;
        if (*c.p == ',') { c.p++; continue; }
        if (*c.p == '}') { c.p++; break; }
        return -1;
    }

    skip_ws(&c);
    if (c.p != c.end) return -1;

    return found ? (int)count : -1;
}

int manager_parse_force_request(const char *json, size_t json_len) {
    if (!json || json_len == 0) return 0;
    JsonCursor c = { json, json + json_len };
    skip_ws(&c);
    if (c.p >= c.end || *c.p != '{') return 0;
    c.p++;
    skip_ws(&c);
    if (c.p < c.end && *c.p == '}') return 0;

    for (;;) {
        char key[32];
        if (parse_string(&c, key, sizeof(key)) != 0) return 0;
        skip_ws(&c);
        if (c.p >= c.end || *c.p != ':') return 0;
        c.p++;
        if (strcmp(key, "force") == 0) {
            int val = 0;
            if (parse_bool(&c, &val) == 0) return val;
            return 0;
        }
        if (skip_value(&c, 0) != 0) return 0;
        skip_ws(&c);
        if (c.p >= c.end || *c.p == '}') return 0;
        if (*c.p == ',') { c.p++; continue; }
        return 0;
    }
}

/* Returns 1 if found, 0 if valid object without target_key, -1 on syntax error. */
static int find_string_recursive(JsonCursor *c, const char *target_key,
                                 char *out, size_t out_cap, int depth) {
    if (depth > 8) return -1;
    skip_ws(c);
    if (c->p >= c->end || *c->p != '{') return -1;
    c->p++;
    skip_ws(c);
    if (c->p < c->end && *c->p == '}') { c->p++; return 0; }

    for (;;) {
        char key[64];
        if (parse_string(c, key, sizeof(key)) != 0) return -1;
        skip_ws(c);
        if (c->p >= c->end || *c->p != ':') return -1;
        c->p++;
        skip_ws(c);
        if (c->p >= c->end) return -1;

        if (strcmp(key, target_key) == 0 && *c->p == '"') {
            return parse_string(c, out, out_cap) == 0 ? 1 : -1;
        }
        if (*c->p == '{') {
            int sub_rc = find_string_recursive(c, target_key, out, out_cap, depth + 1);
            if (sub_rc != 0) return sub_rc;
        } else {
            if (skip_value(c, depth + 1) != 0) return -1;
        }

        skip_ws(c);
        if (c->p >= c->end) return -1;
        if (*c->p == ',') { c->p++; continue; }
        if (*c->p == '}') { c->p++; return 0; }
        return -1;
    }
}

int manager_json_extract_string(const char *json,
                                size_t json_len,
                                const char *key,
                                char *out,
                                size_t out_cap) {
    if (!json || json_len == 0 || !key || !out || out_cap == 0) return -1;
    JsonCursor c = { json, json + json_len };
    return find_string_recursive(&c, key, out, out_cap, 0) == 1 ? 0 : -1;
}

int manager_json_validate_object(const char *json, size_t json_len) {
    if (!json || json_len < 2) return -1;
    JsonCursor c = { json, json + json_len };
    skip_ws(&c);
    if (c.p >= c.end || *c.p != '{') return -1;
    if (skip_value(&c, 0) != 0) return -1;
    skip_ws(&c);
    return (c.p == c.end) ? 0 : -1;
}

size_t manager_json_escape(const char *src, char *dst, size_t dst_cap) {
    if (!dst || dst_cap == 0) return 0;
    if (!src) {
        dst[0] = '\0';
        return 0;
    }
    size_t out = 0;
    for (const unsigned char *p = (const unsigned char *)src; *p; p++) {
        const char *rep = NULL;
        char ubuf[7];
        switch (*p) {
            case '"':  rep = "\\\""; break;
            case '\\': rep = "\\\\"; break;
            case '\b': rep = "\\b"; break;
            case '\f': rep = "\\f"; break;
            case '\n': rep = "\\n"; break;
            case '\r': rep = "\\r"; break;
            case '\t': rep = "\\t"; break;
            default:
                if (*p < 0x20u) {
                    snprintf(ubuf, sizeof(ubuf), "\\u%04x", (unsigned int)*p);
                    rep = ubuf;
                }
                break;
        }
        if (rep) {
            size_t rlen = strlen(rep);
            if (out + rlen >= dst_cap) break;
            memcpy(dst + out, rep, rlen);
            out += rlen;
        } else if (*p >= 0x80u) {
            /* Keep RFC 3629 valid multi-byte UTF-8 sequences intact; replace
             * invalid, overlong, surrogate, >U+10FFFF, or truncated bytes with
             * '?' so emitted JSON is always valid UTF-8. */
            size_t seq_len = 0u;
            if ((*p & 0xE0u) == 0xC0u && *p >= 0xC2u) seq_len = 2u;
            else if ((*p & 0xF0u) == 0xE0u) seq_len = 3u;
            else if ((*p & 0xF8u) == 0xF0u && *p <= 0xF4u) seq_len = 4u;
            size_t avail = 1u;
            while (avail < seq_len && p[avail] != 0u && (p[avail] & 0xC0u) == 0x80u) {
                avail++;
            }
            int valid_seq = (seq_len > 0u && avail == seq_len);
            if (valid_seq && seq_len == 3u) {
                if ((*p == 0xE0u && p[1] < 0xA0u) ||
                    (*p == 0xEDu && p[1] >= 0xA0u)) {
                    valid_seq = 0;
                }
            } else if (valid_seq && seq_len == 4u) {
                if ((*p == 0xF0u && p[1] < 0x90u) ||
                    (*p == 0xF4u && p[1] >= 0x90u)) {
                    valid_seq = 0;
                }
            }
            if (valid_seq) {
                if (out + seq_len >= dst_cap) break;
                memcpy(dst + out, p, seq_len);
                out += seq_len;
                p += seq_len - 1u;
            } else {
                if (out + 1u >= dst_cap) break;
                dst[out++] = '?';
            }
        } else {
            if (out + 1 >= dst_cap) break;
            dst[out++] = (char)*p;
        }
    }
    dst[out] = '\0';
    return out;
}

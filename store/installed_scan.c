// SPDX-License-Identifier: GPL-3.0-or-later
/* Detect installed PS5 Nano Store / Nano JB shortcuts and plan safe batch updates. */

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "installed_scan.h"
#include "manifest_parse.h"

static void trim_crlf(char *s) {
    size_t len = strlen(s);
    while (len > 0 && (s[len - 1] == '\r' || s[len - 1] == '\n' ||
                       s[len - 1] == ' ' || s[len - 1] == '\t')) {
        s[--len] = '\0';
    }
}

static int read_small_file(const char *path, char *buf, size_t cap, size_t *out_len) {
    if (!path || !buf || cap < 2) return -1;
    int open_flags = O_RDONLY;
#ifdef O_NOFOLLOW
    open_flags |= O_NOFOLLOW;
#endif
#ifdef O_CLOEXEC
    open_flags |= O_CLOEXEC;
#endif
    int fd = open(path, open_flags);
    if (fd < 0) return -1;
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        return -1;
    }
    FILE *f = fdopen(fd, "rb");
    if (!f) {
        close(fd);
        return -1;
    }
    size_t n = fread(buf, 1, cap - 1, f);
    int err = ferror(f);
    fclose(f);
    if (err) return -1;
    buf[n] = '\0';
    if (out_len) *out_len = n;
    return 0;
}

int manager_scan_installed(const char *apps_root,
                           const char *title_id,
                           InstalledApp *out) {
    if (!apps_root || !title_id || !out) return -1;
    memset(out, 0, sizeof(*out));
    snprintf(out->title_id, sizeof(out->title_id), "%s", title_id);

    char param_path[320];
    char meta_path[320];
    int pn = snprintf(param_path, sizeof(param_path), "%s/%s/sce_sys/param.json", apps_root, title_id);
    int mn = snprintf(meta_path, sizeof(meta_path), "%s/%s/sce_sys/nano_meta.txt", apps_root, title_id);
    if (pn <= 0 || (size_t)pn >= sizeof(param_path) ||
        mn <= 0 || (size_t)mn >= sizeof(meta_path)) {
        return -1;
    }

    struct stat st;
    if (lstat(param_path, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0) {
        return 0; /* Not installed or corrupt/empty/symlinked param.json */
    }
    out->installed = 1;

    /* Prefer nano_meta.txt written by newer installers and Manager. */
    char buf[4096];
    size_t len = 0;
    if (read_small_file(meta_path, buf, sizeof(buf), &len) == 0 && len > 0) {
        char *line = buf;
        while (line && *line) {
            char *next = strchr(line, '\n');
            if (next) *next++ = '\0';
            trim_crlf(line);
            char *eq = strchr(line, '=');
            if (eq) {
                *eq = '\0';
                const char *k = line;
                const char *v = eq + 1;
                if (strcmp(k, "profile") == 0) {
                    snprintf(out->profile_id, sizeof(out->profile_id), "%s", v);
                } else if (strcmp(k, "version") == 0) {
                    snprintf(out->version, sizeof(out->version), "%s", v);
                } else if (strcmp(k, "app_name") == 0) {
                    snprintf(out->app_name, sizeof(out->app_name), "%s", v);
                } else if (strcmp(k, "repo") == 0) {
                    snprintf(out->repo, sizeof(out->repo), "%s", v);
                } else if (strcmp(k, "sha256") == 0) {
                    snprintf(out->sha256, sizeof(out->sha256), "%s", v);
                    for (char *hp = out->sha256; *hp; hp++) {
                        if (*hp >= 'A' && *hp <= 'F') *hp = (char)(*hp - 'A' + 'a');
                    }
                } else if (strcmp(k, "kind") == 0 && strcmp(v, "homebrew_zip") == 0) {
                    out->kind = MANAGER_KIND_HOMEBREW_ZIP;
                }
            }
            line = next;
        }
        if (out->profile_id[0] != '\0' && out->version[0] != '\0') {
            out->legacy = 0;
            if (out->app_name[0] == '\0' &&
                read_small_file(param_path, buf, sizeof(buf), &len) == 0 && len > 0) {
                (void)manager_json_extract_string(buf, len, "titleName",
                                                  out->app_name, sizeof(out->app_name));
            }
            return 0;
        }
    }

    /* Fallback for shortcuts installed before nano_meta.txt existed. */
    out->legacy = 1;
    snprintf(out->version, sizeof(out->version), "legacy");
    if (read_small_file(param_path, buf, sizeof(buf), &len) == 0 && len > 0) {
        (void)manager_json_extract_string(buf, len, "titleName",
                                          out->app_name, sizeof(out->app_name));
    }
    return 0;
}

int manager_scan_profile_installed(const char *apps_root,
                                   const char *homebrew_root,
                                   const ManagerProfile *p,
                                   InstalledApp *out) {
    if (!p || !out) return -1;
    const char *root = (p->kind == MANAGER_KIND_HOMEBREW_ZIP)
                           ? (homebrew_root && homebrew_root[0] ? homebrew_root : MANAGER_HOMEBREW_ROOT)
                           : apps_root;
    int rc = manager_scan_installed(root, p->title_id, out);
    if (rc == 0) {
        out->kind = p->kind;
    }
    return rc;
}

static int is_valid_local_title_id(const char *tid) {
    if (!tid) return 0;
    for (int i = 0; i < 9; i++) {
        unsigned char c = (unsigned char)tid[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) return 0;
    }
    if (tid[9] != '\0') return 0;
    if (strncmp(tid, "NPXS", 4) == 0) return 0;
    if (strcmp(tid, "WKAL00001") == 0 || strcmp(tid, "WKRL00001") == 0) return 0;
    return 1;
}

static int is_known_legacy_shortcut_tid(const char *tid) {
    static const char *const k_known[] = {
        "WKKS00001", "WKMG00001", "WKPW00001", "WKLN00001",
        "WKEL00001", "WKFT00001", "WKWS00001", "WKSM00001",
        "WKFM00001", "WKSV00001", "WKPK00001", "WKGS00001",
        "WKPB00001", "WKCR00001", "WKAD00001", "WKPM00001",
        "WKDA00001", "WKDT00001", "WKUP00001", "WKNV00001"
    };
    for (size_t i = 0; i < sizeof(k_known) / sizeof(k_known[0]); i++) {
        if (strcmp(tid, k_known[i]) == 0) return 1;
    }
    return 0;
}

static int local_app_rank(const InstalledApp *a) {
    if (strcmp(a->title_id, "WKKS00001") == 0) return 0;
    if (strcmp(a->title_id, "WKMG00001") == 0) return 1;
    return (a->kind == MANAGER_KIND_HOMEBREW_ZIP) ? 3 : 2;
}

static int cmp_installed_app(const void *va, const void *vb) {
    const InstalledApp *a = (const InstalledApp *)va;
    const InstalledApp *b = (const InstalledApp *)vb;
    int ra = local_app_rank(a);
    int rb = local_app_rank(b);
    if (ra != rb) return ra - rb;
    return strcmp(a->title_id, b->title_id);
}

static int has_local_tid(const InstalledApp *list, size_t count, const char *tid) {
    for (size_t i = 0; i < count; i++) {
        if (strcmp(list[i].title_id, tid) == 0) return 1;
    }
    return 0;
}

static void scan_local_root(const char *root,
                            ManagerProfileKind kind,
                            InstalledApp *out,
                            size_t *count,
                            size_t max_items) {
    if (!root || !root[0] || !out || !count || *count >= max_items) return;
    DIR *dir = opendir(root);
    if (!dir) return;

    struct dirent *ent;
    while ((ent = readdir(dir)) != NULL && *count < max_items) {
        const char *tid = ent->d_name;
        if (!is_valid_local_title_id(tid)) continue;
        if (has_local_tid(out, *count, tid)) continue;

        char meta_path[320];
        struct stat st;
        int n = snprintf(meta_path, sizeof(meta_path), "%s/%s/sce_sys/nano_meta.txt", root, tid);
        int has_meta = (n > 0 && (size_t)n < sizeof(meta_path) &&
                        lstat(meta_path, &st) == 0 && S_ISREG(st.st_mode));
        if (!has_meta) {
            if (kind == MANAGER_KIND_SHORTCUT && !is_known_legacy_shortcut_tid(tid)) {
                continue;
            }
            if (kind == MANAGER_KIND_HOMEBREW_ZIP && strcmp(tid, "PPSA99000") != 0) {
                continue;
            }
        }

        InstalledApp inst;
        if (manager_scan_installed(root, tid, &inst) == 0 && inst.installed) {
            /* Skip ShadowMountPlus mirrors of native homebrew packages under
             * /user/app/ so the authoritative /data/homebrew/ scan reports the
             * true kind=homebrew_zip and latest installed version. */
            if (kind == MANAGER_KIND_SHORTCUT && inst.kind == MANAGER_KIND_HOMEBREW_ZIP) {
                continue;
            }
            inst.kind = kind;
            if (kind == MANAGER_KIND_HOMEBREW_ZIP && inst.profile_id[0] == '\0' &&
                strcmp(tid, "PPSA99000") == 0) {
                snprintf(inst.profile_id, sizeof(inst.profile_id), "prosperostore");
            }
            out[(*count)++] = inst;
        }
    }
    closedir(dir);
}

size_t manager_scan_local_installed(const char *apps_root,
                                    const char *homebrew_root,
                                    InstalledApp *out,
                                    size_t max_items) {
    if (!out || max_items == 0) return 0;
    size_t count = 0;
    scan_local_root(apps_root, MANAGER_KIND_SHORTCUT, out, &count, max_items);
    scan_local_root(homebrew_root, MANAGER_KIND_HOMEBREW_ZIP, out, &count, max_items);
    if (count > 1) {
        qsort(out, count, sizeof(out[0]), cmp_installed_app);
    }
    return count;
}

static int meta_has_line_break(const char *s) {
    if (!s) return 0;
    for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
        if (*p == '\n' || *p == '\r') return 1;
    }
    return 0;
}

int manager_write_meta(const char *apps_root,
                       const ManagerProfile *p,
                       const char *version) {
    if (!apps_root || !p || !p->id[0] || !p->title_id[0] || !version || !version[0]) {
        return -1;
    }
    if (meta_has_line_break(p->id) || meta_has_line_break(version) ||
        meta_has_line_break(p->title_id) || meta_has_line_break(p->app_name) ||
        meta_has_line_break(p->repo) || meta_has_line_break(p->sha256)) {
        return -1;
    }
    char meta_path[320];
    char tmp_path[336];
    int mn = snprintf(meta_path, sizeof(meta_path), "%s/%s/sce_sys/nano_meta.txt",
                      apps_root, p->title_id);
    if (mn <= 0 || (size_t)mn >= sizeof(meta_path)) return -1;
    int tn = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", meta_path);
    if (tn <= 0 || (size_t)tn >= sizeof(tmp_path)) return -1;

    struct stat st;
    if ((lstat(meta_path, &st) == 0 && !S_ISREG(st.st_mode)) ||
        (lstat(tmp_path, &st) == 0 && !S_ISREG(st.st_mode))) {
        return -1;
    }

    /* Preserve suppress_app_ids written by the profile's own installer ELF. */
    char suppress_ids[128] = "";
    char prev[1024];
    size_t prev_len = 0;
    if (read_small_file(meta_path, prev, sizeof(prev), &prev_len) == 0 && prev_len > 0) {
        char *line = prev;
        while (line && *line) {
            char *next = strchr(line, '\n');
            if (next) *next++ = '\0';
            trim_crlf(line);
            if (strncmp(line, "suppress_app_ids=", 17) == 0 && line[17] != '\0') {
                snprintf(suppress_ids, sizeof(suppress_ids), "%s", line + 17);
                break;
            }
            line = next;
        }
    }

    int open_flags = O_WRONLY | O_CREAT | O_TRUNC;
#ifdef O_NOFOLLOW
    open_flags |= O_NOFOLLOW;
#endif
#ifdef O_CLOEXEC
    open_flags |= O_CLOEXEC;
#endif
    int fd = open(tmp_path, open_flags, 0644);
    if (fd < 0) return -1;
    FILE *f = fdopen(fd, "wb");
    if (!f) {
        close(fd);
        (void)unlink(tmp_path);
        return -1;
    }
    int rc = fprintf(f, "profile=%s\nversion=%s\ntitle_id=%s\napp_name=%s\n",
                     p->id, version, p->title_id, p->app_name);
    if (rc >= 0 && p->kind == MANAGER_KIND_HOMEBREW_ZIP) {
        rc = fprintf(f, "kind=homebrew_zip\n");
    }
    if (rc >= 0 && p->repo[0] != '\0') {
        rc = fprintf(f, "repo=%s\n", p->repo);
    }
    if (rc >= 0 && p->sha256[0] != '\0') {
        rc = fprintf(f, "sha256=%s\n", p->sha256);
    }
    if (rc >= 0 && suppress_ids[0] != '\0') {
        rc = fprintf(f, "suppress_app_ids=%s\n", suppress_ids);
    }
    int io_err = (rc < 0 || ferror(f) != 0);
    if (fflush(f) != 0) io_err = 1;
    if (!io_err && fsync(fileno(f)) != 0 &&
        errno != EINVAL && errno != ENOTSUP && errno != EROFS) io_err = 1;
    if (fclose(f) != 0) io_err = 1;
    if (io_err) {
        (void)unlink(tmp_path);
        return -1;
    }
    if (p->kind == MANAGER_KIND_HOMEBREW_ZIP) {
        (void)chmod(tmp_path, 0777);
    }
    if (rename(tmp_path, meta_path) != 0) {
        (void)unlink(tmp_path);
        return -1;
    }
    return 0;
}

const ManagerProfile *manager_find_profile(const ManagerManifest *m, const char *id) {
    if (!m || !id || !id[0]) return NULL;
    for (size_t i = 0; i < m->profile_count; i++) {
        if (strcmp(m->profiles[i].id, id) == 0) {
            return &m->profiles[i];
        }
    }
    return NULL;
}

const char *manager_profile_target_version(const ManagerManifest *m,
                                           const ManagerProfile *p) {
    if (p && p->version[0] != '\0') return p->version;
    if (m && m->version[0] != '\0') return m->version;
    return "";
}

int manager_profile_needs_update(const ManagerManifest *m,
                                 const ManagerProfile *p,
                                 const InstalledApp *inst) {
    if (!p || !inst || !inst->installed) return 0;
    if (inst->legacy) return 1;
    const char *target = manager_profile_target_version(m, p);
    if (target[0] != '\0' && strcmp(inst->version, target) != 0) {
        return 1;
    }
    /* Migrate legacy installs (for example from ps5-nano-loader or retired
     * profile IDs such as nano-manager / kstuff-ng / kstuff-shadowmount) to
     * each profile's canonical ID and repository even if sequential version
     * numbers happen to coincide. */
    if (p->repo[0] != '\0' && strcmp(inst->repo, p->repo) != 0) {
        return 1;
    }
    if (inst->profile_id[0] != '\0' && strcmp(inst->profile_id, p->id) != 0) {
        return 1;
    }
    /* Detect installer-engine rebuilds of the same upstream app version via
     * recorded ELF SHA-256 (only when recorded by Nano Store). */
    if (inst->sha256[0] != '\0' && p->sha256[0] != '\0' &&
        strcmp(inst->sha256, p->sha256) != 0) {
        return 1;
    }
    return 0;
}

const ManagerProfile *manager_match_installed_variant(const ManagerManifest *m,
                                                      const InstalledApp *inst) {
    if (!m || !inst || !inst->installed) return NULL;

    /* 1. Exact profile_id match within the same Title ID & kind */
    if (inst->profile_id[0] != '\0') {
        const ManagerProfile *exact = manager_find_profile(m, inst->profile_id);
        if (exact && exact->kind == inst->kind &&
            strcmp(exact->title_id, inst->title_id) == 0) {
            return exact;
        }
    }

    /* 2. Legacy titleName match (distinguishes kstuff-ng vs kstuff-ng + SM+ etc.) */
    if (inst->app_name[0] != '\0') {
        for (size_t i = 0; i < m->profile_count; i++) {
            const ManagerProfile *p = &m->profiles[i];
            if (p->kind == inst->kind &&
                strcmp(p->title_id, inst->title_id) == 0 &&
                strcmp(p->app_name, inst->app_name) == 0) {
                return p;
            }
        }
    }

    /* 3. Fallback to base profile (variant_of == "") for that Title ID & kind */
    for (size_t i = 0; i < m->profile_count; i++) {
        const ManagerProfile *p = &m->profiles[i];
        if (p->kind == inst->kind &&
            strcmp(p->title_id, inst->title_id) == 0 && p->variant_of[0] == '\0') {
            return p;
        }
    }

    /* 4. Final fallback: first profile with that Title ID & kind */
    for (size_t i = 0; i < m->profile_count; i++) {
        if (m->profiles[i].kind == inst->kind &&
            strcmp(m->profiles[i].title_id, inst->title_id) == 0) {
            return &m->profiles[i];
        }
    }
    return NULL;
}

size_t manager_plan_update_all_ex(const ManagerManifest *m,
                                  const char *apps_root,
                                  const char *homebrew_root,
                                  int force,
                                  char out_ids[][48],
                                  size_t max_ids) {
    if (!m || !apps_root || !out_ids || max_ids == 0) return 0;

    char seen_tids[MANAGER_MAX_PROFILES][16];
    ManagerProfileKind seen_kinds[MANAGER_MAX_PROFILES];
    size_t seen_count = 0;
    size_t queued = 0;

    for (size_t i = 0; i < m->profile_count && queued < max_ids; i++) {
        const ManagerProfile *entry = &m->profiles[i];
        const char *tid = entry->title_id;
        int already = 0;
        for (size_t j = 0; j < seen_count; j++) {
            if (seen_kinds[j] == entry->kind && strcmp(seen_tids[j], tid) == 0) {
                already = 1;
                break;
            }
        }
        if (already) continue;
        seen_kinds[seen_count] = entry->kind;
        snprintf(seen_tids[seen_count++], 16, "%s", tid);

        InstalledApp inst;
        if (manager_scan_profile_installed(apps_root, homebrew_root, entry, &inst) != 0 ||
            !inst.installed) {
            continue;
        }

        const ManagerProfile *matched = manager_match_installed_variant(m, &inst);
        if (!matched) continue;

        int needs_update = force || manager_profile_needs_update(m, matched, &inst);
        if (!needs_update) continue;

        snprintf(out_ids[queued++], 48, "%s", matched->id);
    }

    return queued;
}

size_t manager_plan_update_all(const ManagerManifest *m,
                               const char *apps_root,
                               int force,
                               char out_ids[][48],
                               size_t max_ids) {
    return manager_plan_update_all_ex(m, apps_root, MANAGER_HOMEBREW_ROOT, force, out_ids, max_ids);
}

int manager_validate_install_selection(const ManagerManifest *m,
                                       const char (*ids)[48],
                                       size_t count,
                                       char *err_buf,
                                       size_t err_cap) {
    if (!m || !ids || count == 0) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "No profiles selected");
        return -1;
    }
    if (count > MANAGER_MAX_PROFILES) {
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "Too many profiles selected");
        return -1;
    }

    char seen_ids[MANAGER_MAX_PROFILES][48];
    char seen_tids[MANAGER_MAX_PROFILES][16];
    size_t seen = 0;

    for (size_t i = 0; i < count; i++) {
        const ManagerProfile *p = manager_find_profile(m, ids[i]);
        if (!p) {
            if (err_buf && err_cap) {
                snprintf(err_buf, err_cap, "Unknown profile: %s", ids[i]);
            }
            return -1;
        }
        for (size_t j = 0; j < seen; j++) {
            if (strcmp(seen_ids[j], p->id) == 0) {
                if (err_buf && err_cap) {
                    snprintf(err_buf, err_cap, "Duplicate profile selected: %s", p->id);
                }
                return -1;
            }
            if (strcmp(seen_tids[j], p->title_id) == 0) {
                if (err_buf && err_cap) {
                    snprintf(err_buf, err_cap,
                             "Only one variant may be selected for Title ID %s",
                             p->title_id);
                }
                return -1;
            }
        }
        snprintf(seen_ids[seen], 48, "%s", p->id);
        snprintf(seen_tids[seen], 16, "%s", p->title_id);
        seen++;
    }
    return 0;
}

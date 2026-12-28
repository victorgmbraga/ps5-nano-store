// SPDX-License-Identifier: GPL-3.0-or-later
/* Duplicate homescreen shortcut suppression via symlink-safe marker files. */

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "app_suppress.h"

#ifndef WKAL_APP_SUPPRESS_HOST_TEST
extern int sceAppInstUtilInitialize(void);
extern int sceAppInstUtilTerminate(void);
extern int sceAppInstUtilAppUnInstall(const char *title_id);

int wkal_suppress_ps5_uninstall(const char *title_id) {
    if (!wkal_suppress_valid_title_id(title_id))
        return -1;
    if (sceAppInstUtilInitialize() != 0)
        return -1;
    int rc = sceAppInstUtilAppUnInstall(title_id);
    (void)sceAppInstUtilTerminate();
    return rc == 0 ? 0 : -1;
}
#endif

int wkal_suppress_valid_title_id(const char *title_id) {
    if (!title_id)
        return 0;
    for (int i = 0; i < 9; i++) {
        unsigned char c = (unsigned char)title_id[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')))
            return 0;
    }
    if (title_id[9] != '\0')
        return 0;
    /* Never allow suppressing PlayStation system titles (NPXS*). */
    if (strncmp(title_id, "NPXS", 4) == 0)
        return 0;
    return 1;
}

static int remove_tree_no_symlinks(const char *path, int depth) {
    if (depth > 8)
        return -1;

    struct stat st;
    if (lstat(path, &st) != 0)
        return errno == ENOENT ? 0 : -1;

    if (S_ISLNK(st.st_mode) || !S_ISDIR(st.st_mode))
        return unlink(path);

    DIR *dir = opendir(path);
    if (!dir)
        return -1;

    struct dirent *ent;
    int err = 0;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0)
            continue;
        char child[384];
        int n = snprintf(child, sizeof(child), "%s/%s", path, ent->d_name);
        if (n <= 0 || (size_t)n >= sizeof(child)) {
            err = -1;
            continue;
        }
        if (remove_tree_no_symlinks(child, depth + 1) != 0)
            err = -1;
    }
    closedir(dir);

    if (rmdir(path) != 0 && errno != ENOENT)
        err = -1;
    return err;
}

static int normalize_root_path(const char *apps_root, char *out, size_t cap) {
    if (!apps_root || !apps_root[0] || !out || cap < 2)
        return -1;
    int n = snprintf(out, cap, "%s", apps_root);
    if (n <= 0 || (size_t)n >= cap)
        return -1;
    size_t len = (size_t)n;
    while (len > 1 && out[len - 1] == '/') {
        out[--len] = '\0';
    }
    return 0;
}

static int write_marker_file(const char *path) {
    char tmp_path[336];
    int tn = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", path);
    if (tn <= 0 || (size_t)tn >= sizeof(tmp_path))
        return -1;

    (void)unlink(tmp_path);
    int flags = O_WRONLY | O_CREAT | O_EXCL;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    int fd = open(tmp_path, flags, 0644);
    if (fd < 0)
        return -1;

    const char *marker = WKAL_SUPPRESS_MARKER;
    size_t len = strlen(marker);
    size_t off = 0;
    int write_err = 0;
    while (off < len) {
        ssize_t wrote = write(fd, marker + off, len - off);
        if (wrote < 0) {
            if (errno == EINTR)
                continue;
            write_err = 1;
            break;
        }
        if (wrote == 0) {
            write_err = 1;
            break;
        }
        off += (size_t)wrote;
    }
    if (!write_err && fsync(fd) != 0 &&
        errno != EINVAL && errno != ENOTSUP && errno != EROFS) {
        write_err = 1;
    }
    int close_rc = close(fd);
    if (write_err || close_rc != 0 || rename(tmp_path, path) != 0) {
        (void)unlink(tmp_path);
        return -1;
    }
    return 0;
}

static int has_marker_prefix(const char *path) {
    int flags = O_RDONLY | O_NONBLOCK;
#ifdef O_NOFOLLOW
    flags |= O_NOFOLLOW;
#endif
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    int fd = open(path, flags);
    if (fd < 0)
        return 0;

    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) ||
        st.st_size <= 0 || st.st_size > 256) {
        close(fd);
        return 0;
    }

    char buf[64];
    ssize_t got;
    do {
        got = read(fd, buf, sizeof(buf) - 1);
    } while (got < 0 && errno == EINTR);
    close(fd);
    if (got <= 0)
        return 0;
    buf[got] = '\0';

    size_t plen = strlen(WKAL_SUPPRESS_MARKER_PREFIX);
    if ((size_t)got >= plen && memcmp(buf, WKAL_SUPPRESS_MARKER_PREFIX, plen) == 0)
        return 1;
    size_t lplen = strlen(WKAL_SUPPRESS_LEGACY_PREFIX);
    return (size_t)got >= lplen && memcmp(buf, WKAL_SUPPRESS_LEGACY_PREFIX, lplen) == 0;
}

static int suppress_one(const char *apps_root,
                        const char *tid,
                        const char *own_title_id,
                        wkal_suppress_uninstall_fn uninstall_fn) {
    if (!wkal_suppress_valid_title_id(tid))
        return -1;
    if (own_title_id && strcmp(tid, own_title_id) == 0)
        return -1;

    char root_norm[288];
    if (normalize_root_path(apps_root, root_norm, sizeof(root_norm)) != 0)
        return -1;

    struct stat root_st;
    if (lstat(root_norm, &root_st) == 0) {
        if (!S_ISDIR(root_st.st_mode))
            return -1; /* Refuse symlinked or non-directory apps_root */
    } else if (errno != ENOENT) {
        return -1;
    }

    char path[320];
    int n = snprintf(path, sizeof(path), "%s/%s", root_norm, tid);
    if (n <= 0 || (size_t)n >= sizeof(path))
        return -1;

    struct stat st;
    if (lstat(path, &st) == 0) {
        if (S_ISREG(st.st_mode))
            return 0; /* Already blocked by a regular file */
        if (S_ISLNK(st.st_mode))
            return -1; /* Never follow or touch symlinks */
        if (S_ISDIR(st.st_mode)) {
            if (uninstall_fn)
                (void)uninstall_fn(tid);
            if (remove_tree_no_symlinks(path, 0) != 0)
                return -1;
        } else {
            return -1;
        }
    } else if (errno != ENOENT) {
        return -1;
    }

    if (mkdir(root_norm, 0755) != 0 && errno != EEXIST)
        return -1;

    return write_marker_file(path);
}

static int release_one(const char *apps_root, const char *tid) {
    if (!wkal_suppress_valid_title_id(tid))
        return -1;

    char root_norm[288];
    if (normalize_root_path(apps_root, root_norm, sizeof(root_norm)) != 0)
        return -1;

    struct stat root_st;
    if (lstat(root_norm, &root_st) != 0)
        return errno == ENOENT ? 0 : -1;
    if (!S_ISDIR(root_st.st_mode))
        return -1;

    char path[320];
    int n = snprintf(path, sizeof(path), "%s/%s", root_norm, tid);
    if (n <= 0 || (size_t)n >= sizeof(path))
        return -1;

    struct stat st;
    if (lstat(path, &st) != 0)
        return errno == ENOENT ? 0 : -1;

    if (!has_marker_prefix(path))
        return 0; /* Preserve real app directories or unrelated user files */

    return unlink(path) == 0 || errno == ENOENT ? 0 : -1;
}

static int for_each_csv_id(const char *csv_ids,
                           int (*fn)(const char *tid, void *ctx),
                           void *ctx) {
    if (!csv_ids || csv_ids[0] == '\0')
        return 0;

    int rc = 0;
    const char *p = csv_ids;
    while (*p) {
        while (*p == ',' || isspace((unsigned char)*p))
            p++;
        if (!*p)
            break;

        const char *start = p;
        while (*p && *p != ',')
            p++;

        const char *end = p;
        while (end > start && isspace((unsigned char)end[-1]))
            end--;

        size_t len = (size_t)(end - start);
        if (len == 0)
            continue;
        if (len >= 16) {
            rc = -1;
            continue;
        }
        char tid[16];
        memcpy(tid, start, len);
        tid[len] = '\0';

        if (fn(tid, ctx) != 0)
            rc = -1;
    }
    return rc;
}

typedef struct {
    const char *apps_root;
    const char *own_title_id;
    wkal_suppress_uninstall_fn uninstall_fn;
} suppress_ctx_t;

static int apply_cb(const char *tid, void *vctx) {
    suppress_ctx_t *ctx = (suppress_ctx_t *)vctx;
    return suppress_one(ctx->apps_root, tid, ctx->own_title_id, ctx->uninstall_fn);
}

static int release_cb(const char *tid, void *vctx) {
    const char *apps_root = (const char *)vctx;
    return release_one(apps_root, tid);
}

int wkal_suppress_apply(const char *apps_root,
                        const char *csv_ids,
                        const char *own_title_id,
                        wkal_suppress_uninstall_fn uninstall_fn) {
    if (!apps_root || !apps_root[0])
        return -1;
    suppress_ctx_t ctx = {
        .apps_root = apps_root,
        .own_title_id = own_title_id,
        .uninstall_fn = uninstall_fn,
    };
    return for_each_csv_id(csv_ids, apply_cb, &ctx);
}

int wkal_suppress_release(const char *apps_root, const char *csv_ids) {
    if (!apps_root || !apps_root[0])
        return -1;
    return for_each_csv_id(csv_ids, release_cb, (void *)apps_root);
}

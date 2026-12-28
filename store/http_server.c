// SPDX-License-Identifier: GPL-3.0-or-later
/* Hardened loopback HTTP server & batch install/update worker for
 * PS5 Nano Store. */

#include <pthread.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include "assets_index_html.h"
#include "browser_close.h"
#include "http_server.h"
#include "installed_scan.h"
#include "installer_support.h"
#include "manager.h"
#include "manifest_parse.h"
#include "net_client.h"
#include "ps5_exec.h"
#include "sha256.h"
#include "wkali_version.h"
#include "zip_extract.h"

#define MAX_POST_BODY 8192u
#define STATUS_JSON_INIT_CAP (16u * 1024u)
#define STATUS_JSON_MAX_CAP  (256u * 1024u)
#define WORKER_THREAD_STACK_SIZE (256u * 1024u)

#ifndef MHD_HTTP_CONTENT_TOO_LARGE
#define MHD_HTTP_CONTENT_TOO_LARGE 413
#endif

static int spawn_detached_thread(void *(*fn)(void *), void *arg) {
    pthread_attr_t attr;
    if (pthread_attr_init(&attr) != 0) {
        return -1;
    }
    (void)pthread_attr_setstacksize(&attr, WORKER_THREAD_STACK_SIZE);
    (void)pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_t th;
    int rc = pthread_create(&th, &attr, fn, arg);
    (void)pthread_attr_destroy(&attr);
    return rc;
}

atomic_int g_manager_keep_running = 1;

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static ManagerManifest g_manifest;
static int g_manifest_loaded = 0;
static int g_manifest_loading = 0;
static int g_active_workers = 0;
static char g_manifest_error[192] = "";
static char *g_icons_json = NULL;
static ManagerJobState g_job;

static void worker_done(void) {
    pthread_mutex_lock(&g_lock);
    if (g_active_workers > 0) g_active_workers--;
    pthread_mutex_unlock(&g_lock);
}

typedef struct {
    char *body;
    size_t len;
    size_t cap;
    int overflow;
} ConnState;

typedef struct {
    char action[24];
    char version[48];
    ManagerProfile items[MANAGER_MAX_PROFILES];
    size_t count;
} BatchArgs;

static int host_allowed(const char *host) {
    if (!host || host[0] == '\0') return 0;
    char h1[64], h2[64];
    snprintf(h1, sizeof(h1), "127.0.0.1:%d", MANAGER_PORT);
    snprintf(h2, sizeof(h2), "localhost:%d", MANAGER_PORT);
    return strcasecmp(host, h1) == 0 || strcasecmp(host, h2) == 0;
}

static int origin_allowed(const char *origin) {
    if (!origin || origin[0] == '\0') return 1;
    char allowed1[64], allowed2[64];
    snprintf(allowed1, sizeof(allowed1), "http://127.0.0.1:%d", MANAGER_PORT);
    snprintf(allowed2, sizeof(allowed2), "http://localhost:%d", MANAGER_PORT);
    return strcmp(origin, allowed1) == 0 || strcmp(origin, allowed2) == 0;
}

static int action_allowed(const char *method, const char *origin, const char *marker) {
    if (!method || strcmp(method, "POST") != 0) return 0;
    if (!marker || strcmp(marker, "1") != 0) return 0;
    return origin_allowed(origin);
}

static void add_cors(struct MHD_Response *resp, const char *origin) {
    if (origin && origin[0] != '\0' && origin_allowed(origin)) {
        MHD_add_response_header(resp, "Access-Control-Allow-Origin", origin);
        MHD_add_response_header(resp, "Vary", "Origin");
    }
}

typedef struct {
    char *buf;
    size_t len;
    size_t cap;
    int failed;
} StrBuf;

static int sb_reserve(StrBuf *sb, size_t extra) {
    if (sb->failed) return -1;
    if (extra >= STATUS_JSON_MAX_CAP || sb->len > STATUS_JSON_MAX_CAP - extra - 1u) {
        sb->failed = 1;
        return -1;
    }
    size_t need = sb->len + extra + 1u;
    if (need <= sb->cap) return 0;
    size_t ncap = sb->cap ? sb->cap : STATUS_JSON_INIT_CAP;
    while (ncap < need) {
        if (ncap >= STATUS_JSON_MAX_CAP / 2u) {
            ncap = STATUS_JSON_MAX_CAP;
            break;
        }
        ncap *= 2u;
    }
    if (ncap < need) {
        sb->failed = 1;
        return -1;
    }
    char *nb = (char *)realloc(sb->buf, ncap);
    if (!nb) {
        sb->failed = 1;
        return -1;
    }
    sb->buf = nb;
    sb->cap = ncap;
    return 0;
}

static __attribute__((format(printf, 2, 3))) void sb_appendf(StrBuf *sb, const char *fmt, ...) {
    if (sb->failed) return;
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(sb->buf + sb->len, sb->cap - sb->len, fmt, ap);
    va_end(ap);
    if (n < 0) {
        va_end(ap2);
        sb->failed = 1;
        return;
    }
    size_t add = (size_t)n;
    if (sb->len + add >= sb->cap) {
        if (sb_reserve(sb, add) != 0) {
            va_end(ap2);
            return;
        }
        int n2 = vsnprintf(sb->buf + sb->len, sb->cap - sb->len, fmt, ap2);
        va_end(ap2);
        if (n2 < 0 || sb->len + (size_t)n2 >= sb->cap) {
            sb->failed = 1;
            return;
        }
        sb->len += (size_t)n2;
        return;
    }
    va_end(ap2);
    sb->len += add;
}

static void sb_append_jstr(StrBuf *sb, const char *s) {
    char esc[1600];
    manager_json_escape(s ? s : "", esc, sizeof(esc));
    sb_appendf(sb, "\"%s\"", esc);
}

static enum MHD_Result queue_json(struct MHD_Connection *conn,
                                  int status,
                                  const char *origin,
                                  const char *json_str,
                                  int must_free) {
    size_t len = strlen(json_str);
    struct MHD_Response *resp = MHD_create_response_from_buffer(
        len, (void *)json_str,
        must_free ? MHD_RESPMEM_MUST_FREE : MHD_RESPMEM_MUST_COPY);
    if (!resp) {
        if (must_free) free((void *)json_str);
        return MHD_NO;
    }
    MHD_add_response_header(resp, "Content-Type", "application/json; charset=utf-8");
    MHD_add_response_header(resp, "X-Content-Type-Options", "nosniff");
    MHD_add_response_header(resp, "Cache-Control", "no-store");
    add_cors(resp, origin);
    enum MHD_Result ret = MHD_queue_response(conn, (unsigned int)status, resp);
    MHD_destroy_response(resp);
    return ret;
}

static enum MHD_Result queue_error_json(struct MHD_Connection *conn,
                                        int status,
                                        const char *origin,
                                        const char *msg) {
    char buf[320];
    char esc[240];
    manager_json_escape(msg ? msg : "Error", esc, sizeof(esc));
    snprintf(buf, sizeof(buf), "{\"ok\":false,\"error\":\"%s\"}", esc);
    return queue_json(conn, status, origin, buf, 0);
}

/* ── Async manifest refresh worker ─────────────────────────── */

static int fetch_and_parse_manifest(const char *url,
                                    const char *allowed_prefix,
                                    ManagerManifest *out,
                                    char *err,
                                    size_t err_cap) {
    char *raw = NULL;
    size_t raw_len = 0;
    installer_log("[WKMG] Fetching manifest: %s\n", url);
    if (manager_https_get_memory(url, MANAGER_MAX_MANIFEST_SIZE,
                                 &raw, &raw_len, err, err_cap) != 0) {
        installer_log("[WKMG] Manifest fetch failed (%s): %s\n", url, err);
        return -1;
    }
    int rc = manager_manifest_parse(raw, raw_len, allowed_prefix, out, err, err_cap);
    free(raw);
    if (rc != 0) {
        installer_log("[WKMG] Manifest parse failed (%s): %s\n", url, err);
        return -1;
    }
    return 0;
}

static void *refresh_worker(void *arg) {
    (void)arg;
    ManagerManifest *jb_m = (ManagerManifest *)calloc(1, sizeof(*jb_m));
    ManagerManifest *loader_m = (ManagerManifest *)calloc(1, sizeof(*loader_m));
    ManagerManifest *merged = (ManagerManifest *)calloc(1, sizeof(*merged));
    if (!jb_m || !loader_m || !merged) {
        free(jb_m);
        free(loader_m);
        free(merged);
        pthread_mutex_lock(&g_lock);
        g_manifest_loading = 0;
        snprintf(g_manifest_error, sizeof(g_manifest_error),
                 "Out of memory while loading manifests");
        pthread_mutex_unlock(&g_lock);
        worker_done();
        return NULL;
    }

    char jb_err[192] = "";
    char loader_err[192] = "";
    int jb_ok = 0;
    int loader_ok = 0;

    if (atomic_load(&g_manager_keep_running)) {
        jb_ok = (fetch_and_parse_manifest(MANAGER_JB_MANIFEST_URL,
                                          MANAGER_JB_ALLOWED_URL_PREFIX,
                                          jb_m, jb_err, sizeof(jb_err)) == 0);
    }
    if (atomic_load(&g_manager_keep_running)) {
        loader_ok = (fetch_and_parse_manifest(MANAGER_CATALOG_MANIFEST_URL,
                                              MANAGER_ALLOWED_URL_PREFIX,
                                              loader_m, loader_err, sizeof(loader_err)) == 0);
    }
    if (!loader_ok && atomic_load(&g_manager_keep_running)) {
        char fallback_err[192] = "";
        loader_ok = (fetch_and_parse_manifest(MANAGER_MANIFEST_URL,
                                              MANAGER_ALLOWED_URL_PREFIX,
                                              loader_m, fallback_err, sizeof(fallback_err)) == 0);
        if (!loader_ok && fallback_err[0] != '\0') {
            snprintf(loader_err, sizeof(loader_err), "%s", fallback_err);
        }
    }

    if (!atomic_load(&g_manager_keep_running)) {
        free(jb_m);
        free(loader_m);
        free(merged);
        pthread_mutex_lock(&g_lock);
        g_manifest_loading = 0;
        pthread_mutex_unlock(&g_lock);
        worker_done();
        return NULL;
    }

    /* Best-effort fetch of dynamic catalog icons.json only when Store catalog
     * succeeded (avoids adding another 10-30s timeout while offline). */
    char *icons_raw = NULL;
    size_t icons_len = 0;
    char icons_err[128] = "";
    if (loader_ok &&
        manager_https_get_memory(MANAGER_CATALOG_ICONS_URL, MANAGER_MAX_ICONS_SIZE,
                                 &icons_raw, &icons_len, icons_err, sizeof(icons_err)) == 0) {
        /* Trim leading and trailing whitespace before JSON object sanity check. */
        size_t lead = 0;
        while (lead < icons_len && (icons_raw[lead] == ' ' || icons_raw[lead] == '\t' ||
                                    icons_raw[lead] == '\r' || icons_raw[lead] == '\n')) {
            lead++;
        }
        if (lead > 0) {
            icons_len -= lead;
            memmove(icons_raw, icons_raw + lead, icons_len + 1);
        }
        while (icons_len > 0 && (icons_raw[icons_len - 1] == ' ' || icons_raw[icons_len - 1] == '\t' ||
                                 icons_raw[icons_len - 1] == '\r' || icons_raw[icons_len - 1] == '\n')) {
            icons_raw[--icons_len] = '\0';
        }
        if (icons_len >= 2 && memchr(icons_raw, '\0', icons_len) == NULL &&
            manager_json_validate_object(icons_raw, icons_len) == 0) {
            pthread_mutex_lock(&g_lock);
            free(g_icons_json);
            g_icons_json = icons_raw;
            pthread_mutex_unlock(&g_lock);
            icons_raw = NULL;
            installer_log("[WKMG] Dynamic catalog icons loaded (%zu bytes)\n", icons_len);
        } else {
            installer_log("[WKMG] Rejected malformed icons.json (%zu bytes)\n", icons_len);
            free(icons_raw);
            icons_raw = NULL;
        }
    } else {
        installer_log("[WKMG] Optional icons.json unavailable (%s); using built-in icons\n", icons_err);
    }

    if (!jb_ok && !loader_ok) {
        free(jb_m);
        free(loader_m);
        free(merged);
        pthread_mutex_lock(&g_lock);
        g_manifest_loading = 0;
        snprintf(g_manifest_error, sizeof(g_manifest_error),
                 "Failed to fetch catalogs: %s",
                 loader_err[0] ? loader_err : jb_err);
        pthread_mutex_unlock(&g_lock);
        worker_done();
        return NULL;
    }

    if (manager_manifest_merge(jb_ok ? jb_m : NULL,
                               loader_ok ? loader_m : NULL,
                               merged) != 0) {
        free(jb_m);
        free(loader_m);
        free(merged);
        pthread_mutex_lock(&g_lock);
        g_manifest_loading = 0;
        snprintf(g_manifest_error, sizeof(g_manifest_error),
                 "Merged catalog contains no profiles");
        pthread_mutex_unlock(&g_lock);
        worker_done();
        return NULL;
    }

    pthread_mutex_lock(&g_lock);
    g_manifest = *merged;
    g_manifest_loaded = 1;
    g_manifest_loading = 0;
    if (!jb_ok) {
        snprintf(g_manifest_error, sizeof(g_manifest_error),
                 "Nano JB catalog (%s) unavailable: %s", MANAGER_JB_REPO, jb_err);
    } else if (!loader_ok) {
        snprintf(g_manifest_error, sizeof(g_manifest_error),
                 "Nano Store catalog (%s) unavailable: %s", MANAGER_REPO, loader_err);
    } else {
        g_manifest_error[0] = '\0';
    }
    pthread_mutex_unlock(&g_lock);

    installer_log("[WKMG] Catalog ready: store=%s jb=%s (%zu profiles)\n",
                  merged->tag[0] ? merged->tag : "n/a",
                  merged->jb_tag[0] ? merged->jb_tag : "n/a",
                  merged->profile_count);
    free(jb_m);
    free(loader_m);
    free(merged);
    worker_done();
    return NULL;
}

void manager_http_init(void) {
    pthread_mutex_lock(&g_lock);
    memset(&g_manifest, 0, sizeof(g_manifest));
    memset(&g_job, 0, sizeof(g_job));
    g_manifest_loaded = 0;
    g_manifest_loading = 0;
    g_active_workers = 0;
    g_manifest_error[0] = '\0';
    free(g_icons_json);
    g_icons_json = NULL;
    pthread_mutex_unlock(&g_lock);
}

int manager_http_wait_idle(unsigned int timeout_ms) {
    unsigned int elapsed = 0;
    for (;;) {
        pthread_mutex_lock(&g_lock);
        int active = g_active_workers;
        pthread_mutex_unlock(&g_lock);
        if (active == 0) return 0;
        if (elapsed >= timeout_ms) return -1;
        unsigned int step = timeout_ms - elapsed;
        if (step > 50u) step = 50u;
        usleep((useconds_t)step * 1000u);
        elapsed += step;
    }
}

int manager_http_start_refresh(void) {
    pthread_mutex_lock(&g_lock);
    if (!atomic_load(&g_manager_keep_running) || g_job.running) {
        pthread_mutex_unlock(&g_lock);
        return -2;
    }
    if (g_manifest_loading) {
        pthread_mutex_unlock(&g_lock);
        return 1;
    }
    g_manifest_loading = 1;
    g_active_workers++;
    g_manifest_error[0] = '\0';
    pthread_mutex_unlock(&g_lock);

    if (spawn_detached_thread(refresh_worker, NULL) != 0) {
        pthread_mutex_lock(&g_lock);
        g_manifest_loading = 0;
        if (g_active_workers > 0) g_active_workers--;
        snprintf(g_manifest_error, sizeof(g_manifest_error), "Unable to start refresh thread");
        pthread_mutex_unlock(&g_lock);
        return -1;
    }
    return 0;
}

/* ── Async batch install / update worker ───────────────────── */

static void download_progress_cb(size_t done, size_t total, void *ctx) {
    (void)ctx;
    pthread_mutex_lock(&g_lock);
    g_job.bytes_done = done;
    if (total > 0) g_job.bytes_total = total;
    pthread_mutex_unlock(&g_lock);
}

static void *batch_worker(void *arg) {
    BatchArgs *args = (BatchArgs *)arg;

    int has_shortcuts = 0;
    for (size_t i = 0; i < args->count; i++) {
        if (args->items[i].kind == MANAGER_KIND_SHORTCUT) {
            has_shortcuts = 1;
            break;
        }
    }

    if (has_shortcuts && atomic_load(&g_manager_keep_running)) {
        /* Let the 202 JSON response flush to the browser before closing it so each
         * child installer ELF gets a fresh, uncontested PS5 browser session. */
        usleep(400000);
        if (atomic_load(&g_manager_keep_running)) {
            (void)wkal_close_browser();
            (void)wkal_wait_browser_closed(6000u);
        }
        if (atomic_load(&g_manager_keep_running)) {
            usleep(500000);
        }
    }

    if (atomic_load(&g_manager_keep_running) && manager_mkdir_p(MANAGER_TMP_DIR) != 0) {
        installer_log("[WKMG] Warning: mkdir %s failed\n", MANAGER_TMP_DIR);
    }

    size_t ok_count = 0;
    size_t fail_count = 0;
    size_t shortcuts_ok = 0;
    size_t packages_ok = 0;
    int self_updated = 0;
    int aborted_shutdown = 0;

    for (size_t i = 0; i < args->count; i++) {
        if (!atomic_load(&g_manager_keep_running)) {
            aborted_shutdown = 1;
            break;
        }
        const ManagerProfile *p = &args->items[i];
        int is_pkg = (p->kind == MANAGER_KIND_HOMEBREW_ZIP);
        char err[160] = "";
        int item_ok = 0;

        pthread_mutex_lock(&g_lock);
        g_job.current_index = i;
        snprintf(g_job.current_id, sizeof(g_job.current_id), "%s", p->id);
        snprintf(g_job.current_name, sizeof(g_job.current_name), "%s", p->app_name);
        snprintf(g_job.stage, sizeof(g_job.stage), "downloading");
        g_job.bytes_done = 0;
        g_job.bytes_total = p->size;
        pthread_mutex_unlock(&g_lock);

        installer_notify("[%zu/%zu] Downloading %s...", i + 1, args->count, p->app_name);

        char tmp_file[320];
        snprintf(tmp_file, sizeof(tmp_file), "%s/%s", MANAGER_TMP_DIR, p->elf);

        size_t max_bytes = is_pkg ? MANAGER_MAX_ZIP_SIZE : MANAGER_MAX_ELF_SIZE;
        if (manager_https_download_file(p->url, tmp_file, max_bytes,
                                        download_progress_cb, NULL,
                                        err, sizeof(err)) != 0) {
            installer_log("[WKMG] Download failed for %s: %s\n", p->id, err);
            if (!atomic_load(&g_manager_keep_running)) {
                aborted_shutdown = 1;
                break;
            }
        } else if (!atomic_load(&g_manager_keep_running)) {
            (void)remove(tmp_file);
            aborted_shutdown = 1;
            break;
        } else {
            pthread_mutex_lock(&g_lock);
            snprintf(g_job.stage, sizeof(g_job.stage), "verifying");
            pthread_mutex_unlock(&g_lock);

            char actual_sha[65] = "";
            if (manager_sha256_file(tmp_file, actual_sha) != 0) {
                snprintf(err, sizeof(err), "SHA-256 read failed");
            } else if (strcmp(actual_sha, p->sha256) != 0) {
                snprintf(err, sizeof(err), "SHA-256 mismatch");
                installer_log("[WKMG] SHA-256 mismatch for %s (got=%s exp=%s)\n",
                              p->id, actual_sha, p->sha256);
            } else if (is_pkg) {
                pthread_mutex_lock(&g_lock);
                snprintf(g_job.stage, sizeof(g_job.stage), "extracting");
                pthread_mutex_unlock(&g_lock);

                installer_notify("[%zu/%zu] Extracting %s...", i + 1, args->count, p->app_name);

                const char *target_ver = p->version[0] ? p->version : args->version;
                if (manager_zip_install_homebrew(tmp_file, MANAGER_HOMEBREW_ROOT, p,
                                                 target_ver, err, sizeof(err)) == 0) {
                    item_ok = 1;
                    packages_ok++;
                } else {
                    installer_log("[WKMG] Homebrew extract failed for %s: %s\n", p->id, err);
                }
            } else {
                pthread_mutex_lock(&g_lock);
                snprintf(g_job.stage, sizeof(g_job.stage), "installing");
                pthread_mutex_unlock(&g_lock);

                installer_notify("[%zu/%zu] Installing %s...", i + 1, args->count, p->app_name);

                const char *tname = p->thread_name[0] ? p->thread_name : "wkal.elf";
                int is_nano_jb = (strcmp(p->title_id, "WKKS00001") == 0);
                unsigned int run_timeout = is_nano_jb ? 360u : 180u;
                InstalledApp store_before;
                memset(&store_before, 0, sizeof(store_before));
                if (is_nano_jb) {
                    (void)manager_scan_installed(MANAGER_APPS_ROOT, "WKMG00001", &store_before);
                }

                int run_rc = manager_run_installer_elf(tmp_file, tname, run_timeout, err, sizeof(err));
                if (run_rc >= 0) {
                    char param_path[320];
                    struct stat st;
                    snprintf(param_path, sizeof(param_path), "%s/%s/sce_sys/param.json",
                             MANAGER_APPS_ROOT, p->title_id);
                    if (lstat(param_path, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0) {
                        const char *target_ver = p->version[0] ? p->version : args->version;
                        int verified = 1;
                        if (run_rc == 1) {
                            /* ECHILD fallback: exit code unavailable, so confirm the
                             * installer actually wrote the expected version/profile. */
                            InstalledApp post;
                            memset(&post, 0, sizeof(post));
                            if (manager_scan_installed(MANAGER_APPS_ROOT, p->title_id, &post) != 0 ||
                                !post.installed || post.legacy ||
                                strcmp(post.profile_id, p->id) != 0 ||
                                (target_ver[0] && strcmp(post.version, target_ver) != 0)) {
                                verified = 0;
                                snprintf(err, sizeof(err),
                                         "Installer exited without confirming v%s", target_ver);
                            }
                        }
                        if (verified) {
                            if (manager_write_meta(MANAGER_APPS_ROOT, p, target_ver) != 0) {
                                snprintf(err, sizeof(err), "Failed to save install metadata");
                            } else {
                                item_ok = 1;
                                shortcuts_ok++;
                                if (strcmp(p->id, "nano-store") == 0 ||
                                    strcmp(p->title_id, "WKMG00001") == 0) {
                                    self_updated = 1;
                                } else if (is_nano_jb) {
                                    /* Nano JB bundles the Nano Store companion installer;
                                     * if it updated WKMG00001 on disk, stop this older
                                     * daemon so the next launch loads the new Store. */
                                    InstalledApp store_after;
                                    memset(&store_after, 0, sizeof(store_after));
                                    if (manager_scan_installed(MANAGER_APPS_ROOT, "WKMG00001",
                                                               &store_after) == 0 &&
                                        store_after.installed && !store_after.legacy &&
                                        (strcmp(store_after.version, store_before.version) != 0 ||
                                         strcmp(store_after.version, WKAL_FULL_VERSION) != 0)) {
                                        self_updated = 1;
                                    }
                                }
                            }
                        }
                    } else {
                        snprintf(err, sizeof(err), "App directory missing after install");
                    }
                }
            }
            (void)remove(tmp_file);
        }

        if (item_ok) ok_count++;
        else fail_count++;

        pthread_mutex_lock(&g_lock);
        g_job.completed = ok_count;
        g_job.failed = fail_count;
        if (g_job.result_count < MANAGER_MAX_PROFILES) {
            ManagerJobResult *r = &g_job.results[g_job.result_count++];
            memset(r, 0, sizeof(*r));
            snprintf(r->id, sizeof(r->id), "%s", p->id);
            snprintf(r->app_name, sizeof(r->app_name), "%s", p->app_name);
            snprintf(r->title_id, sizeof(r->title_id), "%s", p->title_id);
            r->ok = item_ok;
            snprintf(r->message, sizeof(r->message), "%s", item_ok ? "OK" : err);
        }
        pthread_mutex_unlock(&g_lock);

        if (!atomic_load(&g_manager_keep_running)) {
            aborted_shutdown = 1;
            break;
        }
        if (!is_pkg && i + 1 < args->count) {
            (void)wkal_wait_browser_closed(8000u);
            if (!atomic_load(&g_manager_keep_running)) {
                aborted_shutdown = 1;
                break;
            }
            usleep(700000);
        }
    }

    if (aborted_shutdown || !atomic_load(&g_manager_keep_running)) {
        pthread_mutex_lock(&g_lock);
        g_job.running = 0;
        snprintf(g_job.stage, sizeof(g_job.stage), "aborted");
        snprintf(g_job.summary, sizeof(g_job.summary),
                 "Operation interrupted by shutdown (%zu/%zu completed).",
                 ok_count, args->count);
        pthread_mutex_unlock(&g_lock);
        free(args);
        worker_done();
        return NULL;
    }

    int home_reloaded = 0;
    if (shortcuts_ok > 0) {
        (void)wkal_wait_browser_closed(5000u);
        pthread_mutex_lock(&g_lock);
        snprintf(g_job.stage, sizeof(g_job.stage), "reloading");
        pthread_mutex_unlock(&g_lock);
        home_reloaded = (manager_reload_homescreen() == 0);
        if (home_reloaded) {
            usleep(800000);
        }
    }

    pthread_mutex_lock(&g_lock);
    g_job.running = 0;
    snprintf(g_job.stage, sizeof(g_job.stage), "done");
    if (fail_count == 0) {
        if (packages_ok > 0 && shortcuts_ok == 0) {
            snprintf(g_job.summary, sizeof(g_job.summary),
                     "%zu/%zu completed successfully. ShadowMountPlus will mount native homebrew automatically.",
                     ok_count, args->count);
        } else if (home_reloaded && packages_ok > 0) {
            snprintf(g_job.summary, sizeof(g_job.summary),
                     "%zu/%zu completed successfully. Home screen reloaded; ShadowMountPlus will mount homebrew.",
                     ok_count, args->count);
        } else if (home_reloaded) {
            snprintf(g_job.summary, sizeof(g_job.summary),
                     "%zu/%zu completed successfully. Home screen reloaded.",
                     ok_count, args->count);
        } else {
            snprintf(g_job.summary, sizeof(g_job.summary),
                     "%zu/%zu completed successfully. Reboot PS5 to apply all homescreen changes.",
                     ok_count, args->count);
        }
    } else {
        if (home_reloaded) {
            snprintf(g_job.summary, sizeof(g_job.summary),
                     "%zu/%zu completed (%zu failed). Home screen reloaded. Open Nano Store to check results.",
                     ok_count, args->count, fail_count);
        } else {
            snprintf(g_job.summary, sizeof(g_job.summary),
                     "%zu/%zu completed (%zu failed). Open Nano Store to check results.",
                     ok_count, args->count, fail_count);
        }
    }
    char toast[192];
    snprintf(toast, sizeof(toast), "%s", g_job.summary);
    pthread_mutex_unlock(&g_lock);

    installer_notify("PS5 Nano Store: %s", toast);

    /* Keep Nano Store closed after install/update completes (no browser reopen).
     * For package-only batches where the browser stayed open during extraction,
     * close it now so the user lands back on the PS5 homescreen. */
    if (!has_shortcuts) {
        usleep(400000);
        (void)wkal_close_browser();
    }

    if (self_updated) {
        /* Stop this daemon after a self-update so the next launch from the
         * homescreen loads the newly installed Store binary instead of
         * fast-pathing to the previous daemon on 127.0.0.1:18199. */
        installer_log("[WKMG] Nano Store self-updated; stopping daemon so next launch loads new version.\n");
        atomic_store(&g_manager_keep_running, 0);
    }

    free(args);
    worker_done();
    return NULL;
}

static int start_batch_job(const char *action,
                           const char (*ids)[48],
                           size_t count,
                           char *err_buf,
                           size_t err_cap) {
    pthread_mutex_lock(&g_lock);
    if (!atomic_load(&g_manager_keep_running)) {
        pthread_mutex_unlock(&g_lock);
        snprintf(err_buf, err_cap, "Store is shutting down");
        return -1;
    }
    if (!g_manifest_loaded) {
        pthread_mutex_unlock(&g_lock);
        snprintf(err_buf, err_cap, "Manifest is not loaded yet");
        return -1;
    }
    if (g_job.running) {
        pthread_mutex_unlock(&g_lock);
        snprintf(err_buf, err_cap, "Another operation is already running");
        return -1;
    }
    if (g_manifest_loading) {
        pthread_mutex_unlock(&g_lock);
        snprintf(err_buf, err_cap, "Catalog refresh is in progress");
        return -1;
    }
    if (manager_validate_install_selection(&g_manifest, ids, count, err_buf, err_cap) != 0) {
        pthread_mutex_unlock(&g_lock);
        return -1;
    }

    BatchArgs *args = (BatchArgs *)calloc(1, sizeof(BatchArgs));
    if (!args) {
        pthread_mutex_unlock(&g_lock);
        snprintf(err_buf, err_cap, "Out of memory");
        return -1;
    }
    snprintf(args->action, sizeof(args->action), "%s", action);
    snprintf(args->version, sizeof(args->version), "%s", g_manifest.version);
    args->count = count;
    for (size_t i = 0; i < count; i++) {
        const ManagerProfile *p = manager_find_profile(&g_manifest, ids[i]);
        args->items[i] = *p;
    }

    memset(&g_job, 0, sizeof(g_job));
    g_job.running = 1;
    g_active_workers++;
    snprintf(g_job.action, sizeof(g_job.action), "%s", action);
    snprintf(g_job.stage, sizeof(g_job.stage), "starting");
    g_job.total = count;
    pthread_mutex_unlock(&g_lock);

    if (spawn_detached_thread(batch_worker, args) != 0) {
        free(args);
        pthread_mutex_lock(&g_lock);
        g_job.running = 0;
        if (g_active_workers > 0) g_active_workers--;
        snprintf(g_job.stage, sizeof(g_job.stage), "error");
        pthread_mutex_unlock(&g_lock);
        snprintf(err_buf, err_cap, "Failed to start worker thread");
        return -1;
    }
    return 0;
}

/* ── Status JSON serializer ────────────────────────────────── */

static char *build_status_json(void) {
    char *buf = (char *)malloc(STATUS_JSON_INIT_CAP);
    ManagerManifest *m_copy = (ManagerManifest *)malloc(sizeof(*m_copy));
    ManagerJobState *j_copy = (ManagerJobState *)malloc(sizeof(*j_copy));
    if (!buf || !m_copy || !j_copy) {
        free(buf);
        free(m_copy);
        free(j_copy);
        return NULL;
    }
    buf[0] = '\0';
    StrBuf sb = { buf, 0, STATUS_JSON_INIT_CAP, 0 };

    pthread_mutex_lock(&g_lock);
    *m_copy = g_manifest;
    int m_loaded = g_manifest_loaded;
    int m_loading = g_manifest_loading;
    char m_err[192];
    snprintf(m_err, sizeof(m_err), "%s", g_manifest_error);
    *j_copy = g_job;
    pthread_mutex_unlock(&g_lock);

    const char *m_state = m_loading ? "loading" : (m_loaded ? "ready" : (m_err[0] ? "error" : "idle"));

    sb_appendf(&sb, "{\"manager_version\":");
    sb_append_jstr(&sb, WKAL_FULL_VERSION);
    sb_appendf(&sb, ",\"manifest_state\":");
    sb_append_jstr(&sb, m_state);
    sb_appendf(&sb, ",\"manifest_error\":");
    sb_append_jstr(&sb, m_err);
    sb_appendf(&sb, ",\"release_version\":");
    sb_append_jstr(&sb, m_loaded ? m_copy->version : "");
    sb_appendf(&sb, ",\"release_tag\":");
    sb_append_jstr(&sb, m_loaded ? m_copy->tag : "");
    sb_appendf(&sb, ",\"jb_version\":");
    sb_append_jstr(&sb, m_loaded ? m_copy->jb_version : "");
    sb_appendf(&sb, ",\"jb_tag\":");
    sb_append_jstr(&sb, m_loaded ? m_copy->jb_tag : "");
    sb_appendf(&sb, ",\"generated_at\":");
    sb_append_jstr(&sb, m_loaded ? m_copy->generated_at : "");

    /* Profiles merged with local /user/app scan */
    sb_appendf(&sb, ",\"profiles\":[");
    size_t installed_total = 0;
    size_t updates_total = 0;
    char counted_tids[MANAGER_MAX_PROFILES][16];
    ManagerProfileKind counted_kinds[MANAGER_MAX_PROFILES];
    size_t counted_n = 0;

    if (m_loaded) {
        for (size_t i = 0; i < m_copy->profile_count; i++) {
            const ManagerProfile *p = &m_copy->profiles[i];
            InstalledApp inst;
            (void)manager_scan_profile_installed(MANAGER_APPS_ROOT, MANAGER_HOMEBREW_ROOT, p, &inst);
            const ManagerProfile *matched = manager_match_installed_variant(m_copy, &inst);
            int is_active = inst.installed && matched && strcmp(matched->id, p->id) == 0;
            int update_avail = is_active && manager_profile_needs_update(m_copy, p, &inst);
            const char *target_ver = manager_profile_target_version(m_copy, p);

            int already_counted = 0;
            for (size_t k = 0; k < counted_n; k++) {
                if (counted_kinds[k] == p->kind && strcmp(counted_tids[k], p->title_id) == 0) {
                    already_counted = 1;
                    break;
                }
            }
            if (!already_counted && inst.installed) {
                counted_kinds[counted_n] = p->kind;
                snprintf(counted_tids[counted_n++], 16, "%s", p->title_id);
                installed_total++;
                if (matched && manager_profile_needs_update(m_copy, matched, &inst)) {
                    updates_total++;
                }
            }

            if (i > 0) sb_appendf(&sb, ",");
            sb_appendf(&sb, "{\"id\":");
            sb_append_jstr(&sb, p->id);
            sb_appendf(&sb, ",\"kind\":");
            sb_append_jstr(&sb, p->kind == MANAGER_KIND_HOMEBREW_ZIP ? "homebrew_zip" : "shortcut");
            sb_appendf(&sb, ",\"variant_of\":");
            sb_append_jstr(&sb, p->variant_of);
            sb_appendf(&sb, ",\"app_name\":");
            sb_append_jstr(&sb, p->app_name);
            sb_appendf(&sb, ",\"author\":");
            sb_append_jstr(&sb, p->author);
            sb_appendf(&sb, ",\"title_id\":");
            sb_append_jstr(&sb, p->title_id);
            sb_appendf(&sb, ",\"port\":%d,\"placement\":", p->port);
            sb_append_jstr(&sb, p->placement);
            sb_appendf(&sb, ",\"hide_after_launch\":%s,\"summary\":",
                       p->hide_after_launch ? "true" : "false");
            sb_append_jstr(&sb, p->summary);
            sb_appendf(&sb, ",\"release_version\":");
            sb_append_jstr(&sb, target_ver);
            sb_appendf(&sb, ",\"release_tag\":");
            sb_append_jstr(&sb, p->tag);
            sb_appendf(&sb, ",\"repo\":");
            sb_append_jstr(&sb, p->repo);
            sb_appendf(&sb, ",\"size\":%zu,\"installed\":%s,\"title_installed\":%s,"
                       "\"legacy\":%s,\"installed_version\":",
                       p->size,
                       is_active ? "true" : "false",
                       inst.installed ? "true" : "false",
                       (is_active && inst.legacy) ? "true" : "false");
            sb_append_jstr(&sb, is_active ? inst.version : "");
            sb_appendf(&sb, ",\"update_available\":%s}", update_avail ? "true" : "false");
        }
    }
    sb_appendf(&sb, "],\"installed_count\":%zu,\"updates_count\":%zu",
               installed_total, updates_total);

    /* Dynamic local scan of installed managed shortcuts & homebrew packages
     * (displayed in offline mode before the online manifest loads). */
    sb_appendf(&sb, ",\"local_installed\":[");
    InstalledApp *local_items = (InstalledApp *)calloc(MANAGER_MAX_PROFILES, sizeof(*local_items));
    if (local_items) {
        size_t local_count = manager_scan_local_installed(
            MANAGER_APPS_ROOT, MANAGER_HOMEBREW_ROOT, local_items, MANAGER_MAX_PROFILES);
        for (size_t i = 0; i < local_count; i++) {
            const InstalledApp *inst = &local_items[i];
            if (i > 0) sb_appendf(&sb, ",");
            sb_appendf(&sb, "{\"title_id\":");
            sb_append_jstr(&sb, inst->title_id);
            sb_appendf(&sb, ",\"profile_id\":");
            sb_append_jstr(&sb, inst->profile_id);
            sb_appendf(&sb, ",\"app_name\":");
            sb_append_jstr(&sb, inst->app_name);
            sb_appendf(&sb, ",\"version\":");
            sb_append_jstr(&sb, inst->version);
            sb_appendf(&sb, ",\"kind\":");
            sb_append_jstr(&sb, inst->kind == MANAGER_KIND_HOMEBREW_ZIP ? "homebrew_zip" : "shortcut");
            sb_appendf(&sb, ",\"legacy\":%s}", inst->legacy ? "true" : "false");
        }
        free(local_items);
    }
    sb_appendf(&sb, "]");

    /* Job status */
    sb_appendf(&sb, ",\"job\":{\"running\":%s,\"action\":",
               j_copy->running ? "true" : "false");
    sb_append_jstr(&sb, j_copy->action);
    sb_appendf(&sb, ",\"stage\":");
    sb_append_jstr(&sb, j_copy->stage);
    sb_appendf(&sb, ",\"total\":%zu,\"completed\":%zu,\"failed\":%zu,"
               "\"current_index\":%zu,\"current_id\":",
               j_copy->total, j_copy->completed, j_copy->failed, j_copy->current_index);
    sb_append_jstr(&sb, j_copy->current_id);
    sb_appendf(&sb, ",\"current_name\":");
    sb_append_jstr(&sb, j_copy->current_name);
    sb_appendf(&sb, ",\"bytes_done\":%zu,\"bytes_total\":%zu,\"summary\":",
               j_copy->bytes_done, j_copy->bytes_total);
    sb_append_jstr(&sb, j_copy->summary);
    sb_appendf(&sb, ",\"results\":[");
    for (size_t i = 0; i < j_copy->result_count; i++) {
        const ManagerJobResult *r = &j_copy->results[i];
        if (i > 0) sb_appendf(&sb, ",");
        sb_appendf(&sb, "{\"id\":");
        sb_append_jstr(&sb, r->id);
        sb_appendf(&sb, ",\"app_name\":");
        sb_append_jstr(&sb, r->app_name);
        sb_appendf(&sb, ",\"title_id\":");
        sb_append_jstr(&sb, r->title_id);
        sb_appendf(&sb, ",\"ok\":%s,\"message\":", r->ok ? "true" : "false");
        sb_append_jstr(&sb, r->message);
        sb_appendf(&sb, "}");
    }
    sb_appendf(&sb, "]}}");

    free(m_copy);
    free(j_copy);
    if (sb.failed) {
        free(sb.buf);
        return NULL;
    }
    return sb.buf;
}

/* ── MHD entrypoints ───────────────────────────────────────── */

void manager_http_on_completed(void *cls,
                               struct MHD_Connection *conn,
                               void **con_cls,
                               enum MHD_RequestTerminationCode toe) {
    (void)cls;
    (void)conn;
    (void)toe;
    if (con_cls && *con_cls) {
        ConnState *st = (ConnState *)*con_cls;
        free(st->body);
        free(st);
        *con_cls = NULL;
    }
}

enum MHD_Result manager_http_on_request(void *cls,
                                        struct MHD_Connection *conn,
                                        const char *url,
                                        const char *method,
                                        const char *version,
                                        const char *upload_data,
                                        size_t *upload_data_size,
                                        void **con_cls) {
    (void)cls;
    (void)version;

    const char *host = MHD_lookup_connection_value(conn, MHD_HEADER_KIND, "Host");
    const char *origin = MHD_lookup_connection_value(conn, MHD_HEADER_KIND, "Origin");
    const char *marker = MHD_lookup_connection_value(conn, MHD_HEADER_KIND, "X-WKALI-Request");

    if (!host_allowed(host)) {
        return queue_error_json(conn, MHD_HTTP_FORBIDDEN, NULL, "Forbidden host");
    }

    if (strcmp(method, "OPTIONS") == 0) {
        if (!origin_allowed(origin)) {
            return queue_error_json(conn, MHD_HTTP_FORBIDDEN, NULL, "Forbidden");
        }
        struct MHD_Response *resp = MHD_create_response_from_buffer(0, NULL, MHD_RESPMEM_PERSISTENT);
        if (!resp) return MHD_NO;
        add_cors(resp, origin);
        MHD_add_response_header(resp, "Access-Control-Allow-Methods", "GET, POST, OPTIONS");
        MHD_add_response_header(resp, "Access-Control-Allow-Headers", "Content-Type, X-WKALI-Request");
        enum MHD_Result ret = MHD_queue_response(conn, MHD_HTTP_OK, resp);
        MHD_destroy_response(resp);
        return ret;
    }

    if (*con_cls == NULL) {
        ConnState *st = (ConnState *)calloc(1, sizeof(ConnState));
        if (!st) return MHD_NO;
        *con_cls = st;
        return MHD_YES;
    }

    ConnState *st = (ConnState *)*con_cls;
    if (upload_data_size && *upload_data_size > 0) {
        size_t chunk = *upload_data_size;
        *upload_data_size = 0;
        if (!upload_data || st->overflow || chunk > MAX_POST_BODY - st->len) {
            st->overflow = 1;
            return MHD_YES;
        }
        if (st->len + chunk + 1 > st->cap) {
            size_t ncap = st->cap ? st->cap * 2 : 1024u;
            while (ncap < st->len + chunk + 1) ncap *= 2;
            if (ncap > MAX_POST_BODY + 1) ncap = MAX_POST_BODY + 1;
            char *nb = (char *)realloc(st->body, ncap);
            if (!nb) {
                st->overflow = 1;
                return MHD_YES;
            }
            st->body = nb;
            st->cap = ncap;
        }
        memcpy(st->body + st->len, upload_data, chunk);
        st->len += chunk;
        st->body[st->len] = '\0';
        return MHD_YES;
    }

    if (st->overflow) {
        return queue_error_json(conn, MHD_HTTP_CONTENT_TOO_LARGE, origin, "Request body too large");
    }

    /* Static UI */
    if ((strcmp(url, "/") == 0 || strcmp(url, "/index.html") == 0) &&
        strcmp(method, "GET") == 0) {
        struct MHD_Response *resp = MHD_create_response_from_buffer(
            assets_index_html_size, (void *)assets_index_html, MHD_RESPMEM_PERSISTENT);
        if (!resp) return MHD_NO;
        MHD_add_response_header(resp, "Content-Type", "text/html; charset=utf-8");
        MHD_add_response_header(resp, "X-Content-Type-Options", "nosniff");
        MHD_add_response_header(resp, "Cache-Control", "no-store");
        enum MHD_Result ret = MHD_queue_response(conn, MHD_HTTP_OK, resp);
        MHD_destroy_response(resp);
        return ret;
    }

    /* Status endpoint */
    if (strcmp(url, "/api/status") == 0 && strcmp(method, "GET") == 0) {
        char *json = build_status_json();
        if (!json) {
            return queue_error_json(conn, MHD_HTTP_INTERNAL_SERVER_ERROR, origin, "Out of memory");
        }
        return queue_json(conn, MHD_HTTP_OK, origin, json, 1);
    }

    /* Dynamic catalog icons endpoint (falls back to empty map when offline) */
    if (strcmp(url, "/api/icons") == 0 && strcmp(method, "GET") == 0) {
        char *copy = NULL;
        pthread_mutex_lock(&g_lock);
        if (g_icons_json) {
            copy = strdup(g_icons_json);
        }
        pthread_mutex_unlock(&g_lock);
        if (copy) {
            return queue_json(conn, MHD_HTTP_OK, origin, copy, 1);
        }
        return queue_json(conn, MHD_HTTP_OK, origin, "{\"schema\":1,\"icons\":{}}", 0);
    }

    /* Mutating API endpoints require POST + X-WKALI-Request: 1 + allowed origin */
    if (strncmp(url, "/api/", 5) == 0) {
        if (!action_allowed(method, origin, marker)) {
            int status = (strcmp(method, "POST") != 0)
                             ? MHD_HTTP_METHOD_NOT_ALLOWED
                             : MHD_HTTP_FORBIDDEN;
            return queue_error_json(conn, status, origin,
                                    status == MHD_HTTP_METHOD_NOT_ALLOWED
                                        ? "Method not allowed"
                                        : "Forbidden");
        }

        if (strcmp(url, "/api/refresh") == 0) {
            int rrc = manager_http_start_refresh();
            if (rrc == -2) {
                return queue_error_json(conn, MHD_HTTP_CONFLICT, origin,
                                        "Cannot refresh while an operation is running or shutting down");
            }
            if (rrc < 0) {
                return queue_error_json(conn, MHD_HTTP_INTERNAL_SERVER_ERROR, origin,
                                        "Unable to start refresh worker");
            }
            return queue_json(conn, MHD_HTTP_ACCEPTED, origin, "{\"ok\":true}", 0);
        }

        if (strcmp(url, "/api/install") == 0) {
            char ids[MANAGER_MAX_PROFILES][48];
            int count = manager_parse_ids_request(st->body, st->len, ids, MANAGER_MAX_PROFILES);
            if (count <= 0) {
                return queue_error_json(conn, MHD_HTTP_BAD_REQUEST, origin,
                                        "Select at least one valid profile");
            }
            char err[160] = "";
            if (start_batch_job("install", ids, (size_t)count, err, sizeof(err)) != 0) {
                return queue_error_json(conn, MHD_HTTP_CONFLICT, origin, err);
            }
            return queue_json(conn, MHD_HTTP_ACCEPTED, origin, "{\"ok\":true}", 0);
        }

        if (strcmp(url, "/api/update-all") == 0) {
            int force = manager_parse_force_request(st->body, st->len);
            ManagerManifest *m_copy = (ManagerManifest *)malloc(sizeof(*m_copy));
            if (!m_copy) {
                return queue_error_json(conn, MHD_HTTP_INTERNAL_SERVER_ERROR, origin,
                                        "Out of memory");
            }
            pthread_mutex_lock(&g_lock);
            int loaded = g_manifest_loaded;
            if (loaded) *m_copy = g_manifest;
            pthread_mutex_unlock(&g_lock);

            if (!loaded) {
                free(m_copy);
                return queue_error_json(conn, MHD_HTTP_CONFLICT, origin,
                                        "Manifest is not loaded yet");
            }

            char ids[MANAGER_MAX_PROFILES][48];
            size_t count = manager_plan_update_all(m_copy, MANAGER_APPS_ROOT, force,
                                                   ids, MANAGER_MAX_PROFILES);
            free(m_copy);
            if (count == 0) {
                return queue_json(conn, MHD_HTTP_OK, origin,
                                  "{\"ok\":true,\"queued\":0,\"message\":\"All installed apps are already up to date\"}",
                                  0);
            }
            char err[160] = "";
            if (start_batch_job("update", ids, count, err, sizeof(err)) != 0) {
                return queue_error_json(conn, MHD_HTTP_CONFLICT, origin, err);
            }
            char ok_buf[96];
            snprintf(ok_buf, sizeof(ok_buf), "{\"ok\":true,\"queued\":%zu}", count);
            return queue_json(conn, MHD_HTTP_ACCEPTED, origin, ok_buf, 0);
        }

        if (strcmp(url, "/api/exit") == 0) {
            pthread_mutex_lock(&g_lock);
            int running = g_job.running;
            if (!running) {
                atomic_store(&g_manager_keep_running, 0);
            }
            pthread_mutex_unlock(&g_lock);
            if (running) {
                return queue_error_json(conn, MHD_HTTP_CONFLICT, origin,
                                        "Cannot exit while an operation is running");
            }
            return queue_json(conn, MHD_HTTP_OK, origin, "{\"ok\":true}", 0);
        }
    }

    return queue_error_json(conn, MHD_HTTP_NOT_FOUND, origin, "Not found");
}

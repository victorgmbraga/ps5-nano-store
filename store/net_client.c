// SPDX-License-Identifier: GPL-3.0-or-later
/* Verified HTTPS client for PS5 Nano Store (libcurl + mbedTLS). */

#include <curl/curl.h>
#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "assets_cacert_pem.h"
#include "http_server.h"
#include "net_client.h"
#include "wkali_version.h"

typedef struct {
    CURL *curl;
    char *buf;
    size_t len;
    size_t cap;
    size_t limit;
} MemWriter;

typedef struct {
    CURL *curl;
    FILE *fp;
    size_t written;
    size_t limit;
    ManagerProgressCb cb;
    void *cb_ctx;
    size_t reported_total;
} FileWriter;

static int is_redirect_response(CURL *curl) {
    long code = 0;
    if (curl && curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code) == CURLE_OK) {
        return code >= 300L && code < 400L;
    }
    return 0;
}

static void set_err(char *buf, size_t cap, const char *msg) {
    if (buf && cap > 0) snprintf(buf, cap, "%s", msg);
}

static size_t mem_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    MemWriter *w = (MemWriter *)userdata;
    if (size != 0 && nmemb > SIZE_MAX / size) return 0;
    size_t bytes = size * nmemb;
    if (is_redirect_response(w->curl)) return bytes;
    if (bytes > w->limit - w->len) return 0;

    if (w->len + bytes + 1 > w->cap) {
        size_t new_cap = w->cap ? w->cap * 2 : 16384u;
        while (new_cap < w->len + bytes + 1) new_cap *= 2;
        if (new_cap > w->limit + 1) new_cap = w->limit + 1;
        char *nbuf = (char *)realloc(w->buf, new_cap);
        if (!nbuf) return 0;
        w->buf = nbuf;
        w->cap = new_cap;
    }

    memcpy(w->buf + w->len, ptr, bytes);
    w->len += bytes;
    w->buf[w->len] = '\0';
    return bytes;
}

static size_t file_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    FileWriter *w = (FileWriter *)userdata;
    if (size != 0 && nmemb > SIZE_MAX / size) return 0;
    size_t bytes = size * nmemb;
    if (is_redirect_response(w->curl)) return bytes;
    if (bytes > w->limit - w->written) return 0;

    size_t ok = fwrite(ptr, 1, bytes, w->fp);
    w->written += ok;
    if (w->cb) {
        w->cb(w->written, w->reported_total, w->cb_ctx);
    }
    return ok;
}

static int mem_xferinfo_cb(void *userdata, curl_off_t dltotal, curl_off_t dlnow,
                           curl_off_t ultotal, curl_off_t ulnow) {
    (void)userdata;
    (void)dltotal;
    (void)dlnow;
    (void)ultotal;
    (void)ulnow;
    return atomic_load(&g_manager_keep_running) ? 0 : 1;
}

static int file_xferinfo_cb(void *userdata, curl_off_t dltotal, curl_off_t dlnow,
                            curl_off_t ultotal, curl_off_t ulnow) {
    (void)ultotal;
    (void)ulnow;
    (void)dlnow;
    if (!atomic_load(&g_manager_keep_running)) {
        return 1;
    }
    FileWriter *w = (FileWriter *)userdata;
    long code = 0;
    if (!w->curl ||
        curl_easy_getinfo(w->curl, CURLINFO_RESPONSE_CODE, &code) != CURLE_OK ||
        code != 200L) {
        return 0;
    }
    if (dltotal > 0 && (size_t)dltotal <= w->limit) {
        w->reported_total = (size_t)dltotal;
    }
    if (w->cb) {
        w->cb(w->written, w->reported_total, w->cb_ctx);
    }
    return 0;
}

static CURLcode configure_common_https(CURL *curl, const char *url,
                                       long connect_timeout, long timeout,
                                       size_t max_bytes) {
    CURLcode res;
#define SETOPT(opt, val) do { res = curl_easy_setopt(curl, (opt), (val)); if (res != CURLE_OK) return res; } while (0)
    SETOPT(CURLOPT_URL, url);
    SETOPT(CURLOPT_NOSIGNAL, 1L);
    SETOPT(CURLOPT_CONNECTTIMEOUT, connect_timeout);
    SETOPT(CURLOPT_TIMEOUT, timeout);
    SETOPT(CURLOPT_USERAGENT, "ps5-nano-store/" WKAL_FULL_VERSION);
    SETOPT(CURLOPT_FOLLOWLOCATION, 1L);
    SETOPT(CURLOPT_MAXREDIRS, 5L);
    SETOPT(CURLOPT_MAXFILESIZE_LARGE, (curl_off_t)max_bytes);
    SETOPT(CURLOPT_SSLVERSION, (long)CURL_SSLVERSION_TLSv1_2);
    SETOPT(CURLOPT_SSL_VERIFYPEER, 1L);
    SETOPT(CURLOPT_SSL_VERIFYHOST, 2L);

    struct curl_blob ca_blob = {
        .data = (void *)assets_cacert_pem,
        .len = assets_cacert_pem_size,
        .flags = CURL_BLOB_COPY,
    };
    SETOPT(CURLOPT_CAINFO_BLOB, &ca_blob);

#if LIBCURL_VERSION_NUM >= 0x075500
    SETOPT(CURLOPT_PROTOCOLS_STR, "https");
    SETOPT(CURLOPT_REDIR_PROTOCOLS_STR, "https");
#else
    SETOPT(CURLOPT_PROTOCOLS, (long)CURLPROTO_HTTPS);
    SETOPT(CURLOPT_REDIR_PROTOCOLS, (long)CURLPROTO_HTTPS);
#endif
#undef SETOPT
    return CURLE_OK;
}

int manager_https_get_memory(const char *url,
                             size_t max_bytes,
                             char **out_buf,
                             size_t *out_len,
                             char *err_buf,
                             size_t err_cap) {
    if (!url || strncmp(url, "https://", 8) != 0 || !out_buf || !out_len || max_bytes == 0) {
        set_err(err_buf, err_cap, "Invalid HTTPS URL");
        return -1;
    }
    *out_buf = NULL;
    *out_len = 0;

    CURL *curl = curl_easy_init();
    if (!curl) {
        set_err(err_buf, err_cap, "curl_easy_init failed");
        return -1;
    }

    MemWriter writer = { curl, NULL, 0, 0, max_bytes };
    CURLcode res = configure_common_https(curl, url, 10L, 30L, max_bytes);
    if (res == CURLE_OK) res = curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write_cb);
    if (res == CURLE_OK) res = curl_easy_setopt(curl, CURLOPT_WRITEDATA, &writer);
    if (res == CURLE_OK) res = curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    if (res == CURLE_OK) res = curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, mem_xferinfo_cb);
    if (res == CURLE_OK) res = curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &writer);
    if (res == CURLE_OK) res = curl_easy_perform(curl);

    long status = 0;
    if (res == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
        if (status != 200L) {
            if (err_buf && err_cap) {
                snprintf(err_buf, err_cap, "HTTP status %ld", status);
            }
            curl_easy_cleanup(curl);
            free(writer.buf);
            return -1;
        }
    } else {
        set_err(err_buf, err_cap, curl_easy_strerror(res));
        curl_easy_cleanup(curl);
        free(writer.buf);
        return -1;
    }

    curl_easy_cleanup(curl);
    if (!writer.buf || writer.len == 0) {
        free(writer.buf);
        set_err(err_buf, err_cap, "Empty response body");
        return -1;
    }

    *out_buf = writer.buf;
    *out_len = writer.len;
    return 0;
}

int manager_https_download_file(const char *url,
                                const char *out_path,
                                size_t max_bytes,
                                ManagerProgressCb progress_cb,
                                void *progress_ctx,
                                char *err_buf,
                                size_t err_cap) {
    if (!url || strncmp(url, "https://", 8) != 0 || !out_path || max_bytes == 0) {
        set_err(err_buf, err_cap, "Invalid download arguments");
        return -1;
    }

    char tmp_path[384];
    int n = snprintf(tmp_path, sizeof(tmp_path), "%s.tmp", out_path);
    if (n <= 0 || (size_t)n >= sizeof(tmp_path)) {
        set_err(err_buf, err_cap, "Temp path too long");
        return -1;
    }

    (void)unlink(tmp_path);
    int open_flags = O_WRONLY | O_CREAT | O_EXCL;
#ifdef O_NOFOLLOW
    open_flags |= O_NOFOLLOW;
#endif
#ifdef O_CLOEXEC
    open_flags |= O_CLOEXEC;
#endif
    int fd = open(tmp_path, open_flags, 0644);
    if (fd < 0) {
        set_err(err_buf, err_cap, "Unable to open temp file for writing");
        return -1;
    }
    FILE *fp = fdopen(fd, "wb");
    if (!fp) {
        close(fd);
        (void)unlink(tmp_path);
        set_err(err_buf, err_cap, "Unable to open temp file for writing");
        return -1;
    }

    CURL *curl = curl_easy_init();
    if (!curl) {
        fclose(fp);
        remove(tmp_path);
        set_err(err_buf, err_cap, "curl_easy_init failed");
        return -1;
    }

    FileWriter writer = { curl, fp, 0, max_bytes, progress_cb, progress_ctx, 0 };
    CURLcode res = configure_common_https(curl, url, 15L, 600L, max_bytes);
    if (res == CURLE_OK) res = curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    if (res == CURLE_OK) res = curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 45L);
    if (res == CURLE_OK) res = curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, file_write_cb);
    if (res == CURLE_OK) res = curl_easy_setopt(curl, CURLOPT_WRITEDATA, &writer);
    if (res == CURLE_OK) res = curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    if (res == CURLE_OK) res = curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, file_xferinfo_cb);
    if (res == CURLE_OK) res = curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &writer);
    if (res == CURLE_OK) res = curl_easy_perform(curl);

    long status = 0;
    if (res == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    }
    curl_easy_cleanup(curl);

    int io_err = ferror(fp) != 0;
    if (fflush(fp) != 0) io_err = 1;
    if (!io_err && fsync(fileno(fp)) != 0 &&
        errno != EINVAL && errno != ENOTSUP && errno != EROFS) io_err = 1;
    if (fclose(fp) != 0) io_err = 1;

    if (res != CURLE_OK) {
        remove(tmp_path);
        set_err(err_buf, err_cap, curl_easy_strerror(res));
        return -1;
    }
    if (status != 200L) {
        remove(tmp_path);
        if (err_buf && err_cap) snprintf(err_buf, err_cap, "HTTP status %ld", status);
        return -1;
    }
    if (io_err || writer.written == 0) {
        remove(tmp_path);
        set_err(err_buf, err_cap, "File write failed");
        return -1;
    }
    if (rename(tmp_path, out_path) != 0) {
        remove(tmp_path);
        set_err(err_buf, err_cap, "Unable to finalize downloaded file");
        return -1;
    }
    return 0;
}

#pragma once

#include <stddef.h>

typedef void (*ManagerProgressCb)(size_t bytes_done, size_t bytes_total, void *ctx);

/* Fetch an HTTPS URL into a newly heap-allocated null-terminated buffer.
 * Caller frees *out_buf. Enforces HTTPS-only, TLS verification, and max_bytes.
 * Returns 0 on success, -1 on error (reason written to err_buf). */
int manager_https_get_memory(const char *url,
                             size_t max_bytes,
                             char **out_buf,
                             size_t *out_len,
                             char *err_buf,
                             size_t err_cap);

/* Stream an HTTPS URL to out_path (atomically written via out_path + ".tmp").
 * Enforces HTTPS-only, TLS verification, HTTP 200, and max_bytes.
 * Returns 0 on success, -1 on error (reason written to err_buf). */
int manager_https_download_file(const char *url,
                                const char *out_path,
                                size_t max_bytes,
                                ManagerProgressCb progress_cb,
                                void *progress_ctx,
                                char *err_buf,
                                size_t err_cap);

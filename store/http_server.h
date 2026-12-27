#pragma once

#include <microhttpd.h>
#include <stdatomic.h>

extern atomic_int g_manager_keep_running;

/* Initialize manager HTTP state and mutexes. */
void manager_http_init(void);

/* Kick off an asynchronous manifest.json fetch from GitHub Releases.
 * Returns 0 if started, 1 if already loading, -2 if shutting down or a batch
 * job is running, or -1 if worker thread creation failed. */
int manager_http_start_refresh(void);

/* Wait up to timeout_ms for active background workers (refresh/batch) to finish.
 * Returns 0 if idle, -1 if workers are still running when timeout expires. */
int manager_http_wait_idle(unsigned int timeout_ms);

/* MHD request handler and cleanup callback. */
enum MHD_Result manager_http_on_request(void *cls,
                                        struct MHD_Connection *conn,
                                        const char *url,
                                        const char *method,
                                        const char *version,
                                        const char *upload_data,
                                        size_t *upload_data_size,
                                        void **con_cls);

void manager_http_on_completed(void *cls,
                               struct MHD_Connection *conn,
                               void **con_cls,
                               enum MHD_RequestTerminationCode toe);

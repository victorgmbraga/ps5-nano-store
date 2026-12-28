// SPDX-License-Identifier: GPL-3.0-or-later
/* PS5 Nano Store - Online App Store, Installer & Updater.
 *
 * Runs a loopback-only HTTP UI on 127.0.0.1:18199, fetches the latest release
 * manifest.json catalogs from GitHub Releases over verified HTTPS (libcurl +
 * mbedTLS), detects installed Nano Store / Nano JB apps under /user/app/, and
 * downloads/verifies/executes selected or outdated installer ELFs sequentially
 * via elfldr_spawn().
 */

#include <arpa/inet.h>
#include <curl/curl.h>
#include <errno.h>
#include <microhttpd.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "browser_close.h"
#include "http_server.h"
#include "installer_support.h"
#include "manager.h"
#include "proc_find.h"
#include "ps5_exec.h"
#include "ps5_launcher.h"
#include "wkali_version.h"

extern int sceNetCtlInit(void);
extern int sceUserServiceInitialize(void *);

__attribute__((used)) volatile const char wkmg_version_sig[] =
    "WKMG_VER:" WKAL_FULL_VERSION;

static struct sockaddr_in loopback_addr;

static void init_loopback_addr(void) {
    memset(&loopback_addr, 0, sizeof(loopback_addr));
    loopback_addr.sin_family = AF_INET;
    loopback_addr.sin_port = htons(MANAGER_PORT);
    loopback_addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
#if defined(__FreeBSD__) || defined(__DragonFly__) || \
    defined(__APPLE__) || defined(__PROSPERO__)
    loopback_addr.sin_len = sizeof(loopback_addr);
#endif
}

static void on_term_signal(int sig) {
    (void)sig;
    atomic_store(&g_manager_keep_running, 0);
}

int main(void) {
    syscall(SYS_thr_set_name, -1, MANAGER_THREAD_NAME);

    /* Replace any previous running manager instance (bounded retries; ignore ESRCH). */
    for (int tries = 0; tries < 10; tries++) {
        pid_t prev = wkal_find_pid(MANAGER_THREAD_NAME);
        if (prev <= 0) break;
        if (kill(prev, SIGTERM) != 0) {
            if (errno == ESRCH) continue;
            break;
        }
        int gone = 0;
        for (int t = 0; t < 50; t++) {
            usleep(100000);
            if (kill(prev, 0) != 0 && errno == ESRCH) {
                gone = 1;
                break;
            }
        }
        if (gone) continue;
        if (kill(prev, SIGKILL) != 0 && errno != ESRCH) {
            break;
        }
        usleep(500000);
    }

    installer_log("[WKMG] PS5 Nano Store v%s starting on 127.0.0.1:%d...\n",
                  WKAL_FULL_VERSION, MANAGER_PORT);

    (void)manager_ps5_init_privileges();
    (void)sceNetCtlInit();
    int user_prio = 256;
    (void)sceUserServiceInitialize(&user_prio);

    signal(SIGPIPE, SIG_IGN);
    signal(SIGHUP, SIG_IGN);
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_term_signal;
    sigemptyset(&sa.sa_mask);
    (void)sigaction(SIGTERM, &sa, NULL);
    (void)sigaction(SIGINT, &sa, NULL);

    if (curl_global_init(CURL_GLOBAL_DEFAULT) != 0) {
        installer_notify("PS5 Nano Store: libcurl init failed");
        return 1;
    }

    manager_http_init();

    init_loopback_addr();
    struct MHD_Daemon *daemon = MHD_start_daemon(
        MHD_USE_INTERNAL_POLLING_THREAD | MHD_USE_DEBUG,
        MANAGER_PORT,
        NULL, NULL,
        &manager_http_on_request, NULL,
        MHD_OPTION_SOCK_ADDR, &loopback_addr,
        MHD_OPTION_NOTIFY_COMPLETED, &manager_http_on_completed, NULL,
        MHD_OPTION_THREAD_POOL_SIZE, (unsigned int)4,
        MHD_OPTION_THREAD_STACK_SIZE, (size_t)(256u * 1024u),
        MHD_OPTION_PER_IP_CONNECTION_LIMIT, (unsigned int)16,
        MHD_OPTION_CONNECTION_TIMEOUT, (unsigned int)15,
        MHD_OPTION_END);

    if (!daemon) {
        installer_notify("PS5 Nano Store: HTTP server failed");
        curl_global_cleanup();
        return 1;
    }

    (void)manager_http_start_refresh();

    /* Best-effort RAM-only browser fullscreen patch (1920x1080) so Nano Store
     * opens maximized on the PS5; falls back silently to the normal window. */
    if (atomic_load(&g_manager_keep_running) && manager_enable_browser_fullscreen() == 0) {
        if (atomic_load(&g_manager_keep_running)) {
            (void)wkal_wait_browser_closed(4000u);
        }
        if (atomic_load(&g_manager_keep_running)) {
            usleep(250000);
        }
    }

    if (atomic_load(&g_manager_keep_running)) {
        char url[128];
        snprintf(url, sizeof(url), "http://127.0.0.1:%d/", MANAGER_PORT);
        (void)ps5_launch_browser(url);
    }

    while (atomic_load(&g_manager_keep_running)) {
        usleep(100000);
    }

    usleep(400000);
    (void)wkal_close_browser();
    MHD_stop_daemon(daemon);
    if (manager_http_wait_idle(8000u) == 0) {
        curl_global_cleanup();
    }
    return 0;
}

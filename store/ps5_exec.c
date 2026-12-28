// SPDX-License-Identifier: GPL-3.0-or-later
/* PS5 native ELF execution and HomeUI reload helpers for Nano Store. */

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <ps5/kernel.h>

#include "assets_browser_fullscreen.h"
#include "elfldr.h"
#include "home_placement.h"
#include "http_server.h"
#include "inflate.h"
#include "installer_support.h"
#include "manager.h"
#include "proc_find.h"
#include "ps5_exec.h"
#include "shellui_hide.h"

static void set_err(char *buf, size_t cap, const char *msg) {
    if (buf && cap > 0) snprintf(buf, cap, "%s", msg);
}

int manager_mkdir_p(const char *path) {
    if (!path || !path[0]) return -1;
    char tmp[320];
    int n = snprintf(tmp, sizeof(tmp), "%s", path);
    if (n <= 0 || (size_t)n >= sizeof(tmp)) return -1;

    size_t len = (size_t)n;
    if (len > 1 && tmp[len - 1] == '/') tmp[len - 1] = '\0';

    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(tmp, 0755) != 0) {
                struct stat st;
                if (errno != EEXIST || stat(tmp, &st) != 0 || !S_ISDIR(st.st_mode)) {
                    return -1;
                }
            }
            *p = '/';
        }
    }
    if (mkdir(tmp, 0755) != 0) {
        struct stat st;
        if (errno != EEXIST || stat(tmp, &st) != 0 || !S_ISDIR(st.st_mode)) {
            return -1;
        }
    }
    return 0;
}

static int enable_debug_mode(void) {
    uint8_t qa_flags[16];
    uint32_t sec_flags = 0;
    uint8_t utok_flags = 0;
    uint8_t target_id = 0;

    if (kernel_get_targetid(&target_id) != 0) return -1;
    if (kernel_get_secflags(&sec_flags) != 0) return -1;
    if (kernel_get_utokflags(&utok_flags) != 0) return -1;
    if (kernel_get_qaflags(qa_flags) != 0) return -1;

    if (target_id != 0x82 && kernel_set_targetid(0x82) != 0) return -1;
    if ((utok_flags & 0x01u) != 0x01u && kernel_set_utokflags(utok_flags | 0x01u) != 0) return -1;
    if ((sec_flags & 0x14u) != 0x14u && kernel_set_secflags(sec_flags | 0x14u) != 0) return -1;
    if ((qa_flags[1] & 0x03u) != 0x03u || (qa_flags[2] & 0x01u) != 0x01u) {
        qa_flags[1] |= 0x03u;
        qa_flags[2] |= 0x01u;
        if (kernel_set_qaflags(qa_flags) != 0) return -1;
    }
    return 0;
}

int manager_ps5_init_privileges(void) {
    if (elfldr_raise_privileges(getpid()) != 0) {
        installer_log("[WKMG] elfldr_raise_privileges failed\n");
        return -1;
    }
    if (enable_debug_mode() != 0) {
        installer_log("[WKMG] Warning: enable_debug_mode failed\n");
    }
    return 0;
}

static int spawn_and_wait_elf(const uint8_t *elf_buf,
                              size_t elf_size,
                              const char *thread_name,
                              unsigned int timeout_sec,
                              const char *label,
                              char *err_buf,
                              size_t err_cap) {
    if (elfldr_sanity_check(elf_buf, elf_size) != 0) {
        set_err(err_buf, err_cap, "Downloaded file is not a valid PS5 ELF");
        return -1;
    }

    char *const argv[] = {(char *)thread_name, 0};
    signal(SIGCHLD, SIG_DFL);

    /* Temporarily switch SIGTERM/SIGINT to SIG_DFL around elfldr_spawn() so a
     * caught signal cannot EINTR kevent()/waitpid() and trigger free(stack) UAF
     * on the RFMEM child stack, without leaving signals blocked/ignored across
     * execve() in the spawned installer process. */
    struct sigaction dfl, old_term, old_int;
    memset(&dfl, 0, sizeof(dfl));
    dfl.sa_handler = SIG_DFL;
    sigemptyset(&dfl.sa_mask);
    (void)sigaction(SIGTERM, &dfl, &old_term);
    (void)sigaction(SIGINT, &dfl, &old_int);
    pid_t child = -1;
    if (atomic_load(&g_manager_keep_running)) {
        child = elfldr_spawn(-1, argv, elf_buf, elf_size);
    }
    (void)sigaction(SIGTERM, &old_term, NULL);
    (void)sigaction(SIGINT, &old_int, NULL);

    if (child <= 0) {
        set_err(err_buf, err_cap,
                atomic_load(&g_manager_keep_running) ? "elfldr_spawn failed" : "Interrupted by shutdown");
        return -1;
    }

    installer_log("[WKMG] Spawned %s (%s, pid=%d), waiting for completion...\n",
                  thread_name, label, (int)child);

    unsigned int max_ticks = (timeout_sec > 0 ? timeout_sec : 180u) * 5u; /* 200ms ticks */
    int exited = 0;
    int exit_ok = 0;
    int exit_unknown = 0;
    int aborted = 0;

    for (unsigned int tick = 0; tick < max_ticks; tick++) {
        int status = 0;
        pid_t w = waitpid(child, &status, WNOHANG);
        if (w == child) {
            exited = 1;
            exit_ok = (WIFEXITED(status) && WEXITSTATUS(status) == 0);
            if (!exit_ok && err_buf && err_cap) {
                if (WIFEXITED(status)) {
                    snprintf(err_buf, err_cap, "%s exited with code %d",
                             label, WEXITSTATUS(status));
                } else if (WIFSIGNALED(status)) {
                    snprintf(err_buf, err_cap, "%s terminated by signal %d",
                             label, WTERMSIG(status));
                } else {
                    snprintf(err_buf, err_cap, "%s exited abnormally", label);
                }
            }
            break;
        }
        if (w < 0 && errno == ECHILD) {
            /* Already reaped; poll process liveness strictly (require explicit
             * 0 from wkal_find_pid so transient sysctl errors never short-circuit). */
            if ((kill(child, 0) != 0 && errno == ESRCH) &&
                wkal_find_pid(thread_name) == 0) {
                exited = 1;
                exit_ok = 1;
                exit_unknown = 1;
                break;
            }
        }
        if (!atomic_load(&g_manager_keep_running)) {
            aborted = 1;
            break;
        }
        usleep(200000);
    }

    if (!exited) {
        int reaped = 0;
        if (aborted) {
            (void)kill(child, SIGTERM);
            for (int t = 0; t < 15; t++) {
                usleep(200000);
                pid_t w = waitpid(child, NULL, WNOHANG);
                if (w == child || (w < 0 && errno == ECHILD && kill(child, 0) != 0 && errno == ESRCH)) {
                    reaped = 1;
                    break;
                }
            }
        }
        if (!reaped) {
            (void)kill(child, SIGKILL);
            for (int reap = 0; reap < 10; reap++) {
                pid_t w = waitpid(child, NULL, WNOHANG);
                if (w == child || (w < 0 && errno == ECHILD)) break;
                usleep(100000);
            }
        }
        /* If Nano JB (wkks.elf) timed out or was interrupted while running its
         * bundled Nano Store companion installer (wkmn.elf), stop the grandchild
         * too so it cannot contest the PS5 browser with subsequent batch items. */
        if (strcmp(thread_name, "wkks.elf") == 0) {
            pid_t comp = wkal_find_pid("wkmn.elf");
            if (comp > 0) {
                (void)kill(comp, SIGKILL);
            }
        }
        if (err_buf && err_cap) {
            snprintf(err_buf, err_cap, "%s %s", label,
                     aborted ? "interrupted by shutdown" : "timed out");
        }
        return -1;
    }

    if (!exit_ok) return -1;
    return exit_unknown ? 1 : 0;
}

int manager_run_installer_elf(const char *elf_path,
                              const char *thread_name,
                              unsigned int timeout_sec,
                              char *err_buf,
                              size_t err_cap) {
    if (!elf_path || !thread_name || !thread_name[0]) {
        set_err(err_buf, err_cap, "Invalid installer ELF arguments");
        return -1;
    }

    int open_flags = O_RDONLY;
#ifdef O_NOFOLLOW
    open_flags |= O_NOFOLLOW;
#endif
#ifdef O_CLOEXEC
    open_flags |= O_CLOEXEC;
#endif
    int fd = open(elf_path, open_flags);
    if (fd < 0) {
        set_err(err_buf, err_cap, "Failed to open downloaded ELF");
        return -1;
    }

    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size <= 0 ||
        (size_t)st.st_size > MANAGER_MAX_ELF_SIZE) {
        close(fd);
        set_err(err_buf, err_cap, "Downloaded ELF has invalid size");
        return -1;
    }

    FILE *f = fdopen(fd, "rb");
    if (!f) {
        close(fd);
        set_err(err_buf, err_cap, "Failed to wrap downloaded ELF");
        return -1;
    }

    size_t elf_size = (size_t)st.st_size;
    uint8_t *elf_buf = (uint8_t *)malloc(elf_size);
    if (!elf_buf) {
        fclose(f);
        set_err(err_buf, err_cap, "Out of memory loading installer ELF");
        return -1;
    }

    size_t got = fread(elf_buf, 1, elf_size, f);
    fclose(f);
    if (got != elf_size) {
        free(elf_buf);
        set_err(err_buf, err_cap, "Short read on downloaded ELF");
        return -1;
    }

    int rc = spawn_and_wait_elf(elf_buf, elf_size, thread_name, timeout_sec,
                                "Installer", err_buf, err_cap);
    free(elf_buf);
    return rc;
}

static pthread_mutex_t g_reload_lock = PTHREAD_MUTEX_INITIALIZER;

int manager_reload_homescreen(void) {
    pthread_mutex_lock(&g_reload_lock);
    wkal_home_clear_query_cache();
    enum wkal_shellui_hide_status st = wkal_shellui_reload_home();
    pthread_mutex_unlock(&g_reload_lock);

    if (st == WKAL_SH_APPLIED) {
        installer_log("[WKMG] Reloaded PS5 HomeUI (NPXS40002) in place.\n");
        return 0;
    }
    installer_log("[WKMG] HomeUI reload skipped/failed (status=%d); user can reboot.\n",
                  (int)st);
    return -1;
}

int manager_enable_browser_fullscreen(void) {
    if (assets_browser_fullscreen_z_size == 0 || assets_browser_fullscreen_raw_size == 0) {
        return -1;
    }

    uint8_t *elf_buf = (uint8_t *)malloc(assets_browser_fullscreen_raw_size);
    if (!elf_buf) {
        installer_log("[WKMG] Browser fullscreen skipped: out of memory\n");
        return -1;
    }

    unsigned long dest_len = (unsigned long)assets_browser_fullscreen_raw_size;
    unsigned long src_len = (unsigned long)assets_browser_fullscreen_z_size;
    int prc = puff(elf_buf, &dest_len, assets_browser_fullscreen_z, &src_len);
    if (prc != 0 || dest_len != (unsigned long)assets_browser_fullscreen_raw_size ||
        src_len != (unsigned long)assets_browser_fullscreen_z_size) {
        free(elf_buf);
        installer_log("[WKMG] Browser fullscreen inflate failed (rc=%d)\n", prc);
        return -1;
    }

    char fs_err[128] = "";
    int rc = spawn_and_wait_elf(elf_buf, assets_browser_fullscreen_raw_size,
                                "wkfs.elf", 20u, "Browser fullscreen helper",
                                fs_err, sizeof(fs_err));
    free(elf_buf);

    if (rc < 0) {
        installer_log("[WKMG] Browser fullscreen skipped (%s); continuing in normal window.\n",
                      fs_err[0] ? fs_err : "failed");
        return -1;
    }

    installer_log("[WKMG] Browser fullscreen helper applied.\n");
    return 0;
}

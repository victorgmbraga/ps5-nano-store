// SPDX-License-Identifier: GPL-3.0-or-later
/* PS5 native ELF execution and homescreen app uninstallation for Nano Store. */

#include <dirent.h>
#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <ps5/kernel.h>

#include "app_suppress.h"
#include "assets_browser_fullscreen.h"
#include "elfldr.h"
#include "home_placement.h"
#include "inflate.h"
#include "installer_support.h"
#include "manager.h"
#include "ps5_exec.h"
#include "shellui_hide.h"

extern int sceAppInstUtilInitialize(void);
extern int sceAppInstUtilTerminate(void);
extern int sceAppInstUtilAppUnInstall(const char *title_id);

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
            if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
            *p = '/';
        }
    }
    if (mkdir(tmp, 0755) != 0 && errno != EEXIST) return -1;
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

int manager_run_installer_elf(const char *elf_path,
                              const char *thread_name,
                              unsigned int timeout_sec,
                              char *err_buf,
                              size_t err_cap) {
    if (!elf_path || !thread_name || !thread_name[0]) {
        set_err(err_buf, err_cap, "Invalid installer ELF arguments");
        return -1;
    }

    struct stat st;
    if (stat(elf_path, &st) != 0 || st.st_size <= 0 ||
        (size_t)st.st_size > MANAGER_MAX_ELF_SIZE) {
        set_err(err_buf, err_cap, "Downloaded ELF has invalid size");
        return -1;
    }

    size_t elf_size = (size_t)st.st_size;
    uint8_t *elf_buf = (uint8_t *)malloc(elf_size);
    if (!elf_buf) {
        set_err(err_buf, err_cap, "Out of memory loading installer ELF");
        return -1;
    }

    FILE *f = fopen(elf_path, "rb");
    if (!f) {
        free(elf_buf);
        set_err(err_buf, err_cap, "Failed to open downloaded ELF");
        return -1;
    }
    size_t got = fread(elf_buf, 1, elf_size, f);
    fclose(f);
    if (got != elf_size) {
        free(elf_buf);
        set_err(err_buf, err_cap, "Short read on downloaded ELF");
        return -1;
    }

    if (elfldr_sanity_check(elf_buf, elf_size) != 0) {
        free(elf_buf);
        set_err(err_buf, err_cap, "Downloaded file is not a valid PS5 ELF");
        return -1;
    }

    char *const argv[] = {(char *)thread_name, 0};
    signal(SIGCHLD, SIG_DFL);
    pid_t child = elfldr_spawn(-1, argv, elf_buf, elf_size);
    free(elf_buf);

    if (child <= 0) {
        set_err(err_buf, err_cap, "elfldr_spawn failed for installer ELF");
        return -1;
    }

    installer_log("[WKMG] Spawned %s (pid=%d), waiting for completion...\n",
                  thread_name, (int)child);

    unsigned int max_ticks = (timeout_sec > 0 ? timeout_sec : 180u) * 5u; /* 200ms ticks */
    int exited = 0;
    int exit_ok = 0;

    for (unsigned int tick = 0; tick < max_ticks; tick++) {
        int status = 0;
        pid_t w = waitpid(child, &status, WNOHANG);
        if (w == child) {
            exited = 1;
            exit_ok = (WIFEXITED(status) && WEXITSTATUS(status) == 0);
            if (!exit_ok && err_buf && err_cap) {
                if (WIFEXITED(status)) {
                    snprintf(err_buf, err_cap, "Installer exited with code %d",
                             WEXITSTATUS(status));
                } else if (WIFSIGNALED(status)) {
                    snprintf(err_buf, err_cap, "Installer terminated by signal %d",
                             WTERMSIG(status));
                } else {
                    snprintf(err_buf, err_cap, "Installer exited abnormally");
                }
            }
            break;
        }
        if (w < 0 && errno == ECHILD) {
            /* Already reaped; poll process liveness by pid and thread name. */
            if ((kill(child, 0) != 0 && errno == ESRCH) &&
                elfldr_find_pid(thread_name) <= 0) {
                exited = 1;
                exit_ok = 1;
                break;
            }
        }
        usleep(200000);
    }

    if (!exited) {
        (void)kill(child, SIGKILL);
        (void)waitpid(child, NULL, WNOHANG);
        set_err(err_buf, err_cap, "Installer timed out");
        return -1;
    }

    return exit_ok ? 0 : -1;
}

static int remove_tree_no_symlinks(const char *path, int depth) {
    if (depth > 8) return -1;
    struct stat st;
    if (lstat(path, &st) != 0) {
        return errno == ENOENT ? 0 : -1;
    }
    if (S_ISLNK(st.st_mode)) {
        return unlink(path);
    }
    if (!S_ISDIR(st.st_mode)) {
        return unlink(path);
    }

    DIR *dir = opendir(path);
    if (!dir) return -1;
    struct dirent *ent;
    int err = 0;
    while ((ent = readdir(dir)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        char child[384];
        int n = snprintf(child, sizeof(child), "%s/%s", path, ent->d_name);
        if (n <= 0 || (size_t)n >= sizeof(child)) {
            err = -1;
            continue;
        }
        if (remove_tree_no_symlinks(child, depth + 1) != 0) err = -1;
    }
    closedir(dir);
    if (rmdir(path) != 0 && errno != ENOENT) err = -1;
    return err;
}

static void read_meta_suppress_ids(const char *apps_root,
                                   const char *title_id,
                                   char *out,
                                   size_t out_cap) {
    if (!out || out_cap == 0) return;
    out[0] = '\0';

    char meta_path[320];
    snprintf(meta_path, sizeof(meta_path), "%s/%s/sce_sys/nano_meta.txt",
             apps_root, title_id);
    FILE *f = fopen(meta_path, "rb");
    if (f) {
        char buf[1024];
        size_t n = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
        buf[n] = '\0';
        char *line = buf;
        while (line && *line) {
            char *next = strchr(line, '\n');
            if (next) *next++ = '\0';
            size_t len = strlen(line);
            while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n' ||
                               line[len - 1] == ' ' || line[len - 1] == '\t')) {
                line[--len] = '\0';
            }
            if (strncmp(line, "suppress_app_ids=", 17) == 0 && line[17] != '\0') {
                snprintf(out, out_cap, "%s", line + 17);
                return;
            }
            line = next;
        }
    }

    /* Built-in fallback for profiles that suppress upstream duplicate shortcuts. */
    if (strcmp(title_id, "WKFM00001") == 0) {
        snprintf(out, out_cap, "FMGR88888");
    } else if (strcmp(title_id, "WKWS00001") == 0) {
        snprintf(out, out_cap, "FAKE00000");
    }
}

int manager_uninstall_title(const char *apps_root,
                            const char *title_id,
                            char *err_buf,
                            size_t err_cap) {
    if (!apps_root || !title_id || strlen(title_id) != 9) {
        set_err(err_buf, err_cap, "Invalid Title ID");
        return -1;
    }

    char suppress_ids[64] = "";
    read_meta_suppress_ids(apps_root, title_id, suppress_ids, sizeof(suppress_ids));

    int init_rc = sceAppInstUtilInitialize();
    if (init_rc != 0) {
        if (err_buf && err_cap) {
            snprintf(err_buf, err_cap, "sceAppInstUtilInitialize failed (0x%08X)", init_rc);
        }
        return -1;
    }

    int rc = sceAppInstUtilAppUnInstall(title_id);
    sceAppInstUtilTerminate();

    char dir_path[320];
    snprintf(dir_path, sizeof(dir_path), "%s/%s", apps_root, title_id);
    int rm_rc = remove_tree_no_symlinks(dir_path, 0);

    if (suppress_ids[0] != '\0') {
        (void)wkal_suppress_release(apps_root, suppress_ids);
    }

    if (rc != 0 && rm_rc != 0) {
        if (err_buf && err_cap) {
            snprintf(err_buf, err_cap, "Uninstall failed (0x%08X)", rc);
        }
        return -1;
    }

    installer_log("[WKMG] Uninstalled %s (sceAppInstUtil=0x%08X)\n", title_id, rc);
    return 0;
}

int manager_uninstall_homebrew(const char *apps_root,
                               const char *homebrew_root,
                               const char *title_id,
                               char *err_buf,
                               size_t err_cap) {
    if (!homebrew_root || !title_id || strlen(title_id) != 9) {
        set_err(err_buf, err_cap, "Invalid homebrew Title ID");
        return -1;
    }

    int appinst_rc = -1;
    if (sceAppInstUtilInitialize() == 0) {
        appinst_rc = sceAppInstUtilAppUnInstall(title_id);
        sceAppInstUtilTerminate();
    }

    char hb_dir[320];
    snprintf(hb_dir, sizeof(hb_dir), "%s/%s", homebrew_root, title_id);
    int hb_rm_rc = remove_tree_no_symlinks(hb_dir, 0);

    if (apps_root && apps_root[0] != '\0') {
        char app_dir[320];
        snprintf(app_dir, sizeof(app_dir), "%s/%s", apps_root, title_id);
        (void)remove_tree_no_symlinks(app_dir, 0);
    }

    if (hb_rm_rc != 0) {
        set_err(err_buf, err_cap, "Failed to remove homebrew folder");
        return -1;
    }

    installer_log("[WKMG] Uninstalled homebrew %s from %s (sceAppInstUtil=0x%08X)\n",
                  title_id, hb_dir, appinst_rc);
    return 0;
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
    if (prc != 0 || dest_len != (unsigned long)assets_browser_fullscreen_raw_size) {
        free(elf_buf);
        installer_log("[WKMG] Browser fullscreen inflate failed (rc=%d)\n", prc);
        return -1;
    }

    if (elfldr_sanity_check(elf_buf, assets_browser_fullscreen_raw_size) != 0) {
        free(elf_buf);
        installer_log("[WKMG] Browser fullscreen ELF sanity check failed\n");
        return -1;
    }

    const char *tname = "wkfs.elf";
    char *const argv[] = {(char *)tname, 0};
    signal(SIGCHLD, SIG_DFL);
    pid_t child = elfldr_spawn(-1, argv, elf_buf, assets_browser_fullscreen_raw_size);
    free(elf_buf);

    if (child <= 0) {
        installer_log("[WKMG] Browser fullscreen spawn failed\n");
        return -1;
    }

    const unsigned int max_ticks = 20u * 5u; /* 20s max wait (200ms ticks) */
    int exited = 0;
    int exit_ok = 0;
    for (unsigned int tick = 0; tick < max_ticks; tick++) {
        int status = 0;
        pid_t w = waitpid(child, &status, WNOHANG);
        if (w == child) {
            exited = 1;
            exit_ok = (WIFEXITED(status) && WEXITSTATUS(status) == 0);
            break;
        }
        if (w < 0 && errno == ECHILD) {
            if ((kill(child, 0) != 0 && errno == ESRCH) &&
                elfldr_find_pid(tname) <= 0) {
                exited = 1;
                exit_ok = 1;
                break;
            }
        }
        usleep(200000);
    }

    if (!exited) {
        (void)kill(child, SIGKILL);
        (void)waitpid(child, NULL, WNOHANG);
        installer_log("[WKMG] Browser fullscreen helper timed out; continuing in normal window.\n");
        return -1;
    }

    installer_log("[WKMG] Browser fullscreen helper exited (ok=%d).\n", exit_ok);
    return exit_ok ? 0 : -1;
}

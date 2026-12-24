#pragma once

#include <stddef.h>

/* Ensure ptrace/debug mode and root/jail-escaped privileges are active so
 * elfldr_spawn() can execute downloaded installer ELFs. Returns 0 on success. */
int manager_ps5_init_privileges(void);

/* Load a verified installer ELF from disk, sanity-check it, spawn it via
 * elfldr_spawn(), and wait up to timeout_sec for it to finish cleanly.
 * Returns 0 if the installer exited with status 0, -1 otherwise. */
int manager_run_installer_elf(const char *elf_path,
                              const char *thread_name,
                              unsigned int timeout_sec,
                              char *err_buf,
                              size_t err_cap);

/* Uninstall a known Nano Store / Nano JB homescreen app via sceAppInstUtilAppUnInstall
 * and remove any leftover files under /user/app/<title_id> safely without
 * following symlinks. Returns 0 on success, -1 on error. */
int manager_uninstall_title(const char *apps_root,
                            const char *title_id,
                            char *err_buf,
                            size_t err_cap);

/* Uninstall a managed native PS5 homebrew_zip package: best-effort
 * sceAppInstUtilAppUnInstall(title_id) plus safe recursive deletion of
 * <homebrew_root>/<title_id> (and any residual <apps_root>/<title_id>).
 * Saved data is never touched. Returns 0 on success, -1 on error. */
int manager_uninstall_homebrew(const char *apps_root,
                               const char *homebrew_root,
                               const char *title_id,
                               char *err_buf,
                               size_t err_cap);

/* Create directory hierarchy (like mkdir -p). Returns 0 on success. */
int manager_mkdir_p(const char *path);

/* Clear NPXS40002's fast-boot AsyncStorage query cache and reload the PS5
 * HomeUI (NPXS40002) in place via SceShellUI without rebooting.
 * Returns 0 if reloaded, -1 if unavailable or failed. */
int manager_reload_homescreen(void);

/* Apply the RAM-only PS5 web browser fullscreen patch (1920x1080) by inflating
 * and running the embedded web-browser-fullscreen helper in a child process.
 * Best-effort and non-fatal: returns 0 if applied, -1 otherwise. */
int manager_enable_browser_fullscreen(void);

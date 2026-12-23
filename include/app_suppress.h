#pragma once

/* Suppress duplicate homescreen shortcuts installed by bundled upstream
 * daemons (for example FMGR88888 from ps5-web-file-manager or FAKE00000 from
 * websrv) without modifying the upstream ELF binaries.
 *
 * Placing a small regular marker file at <apps_root>/<TITLE_ID> causes
 * upstream's mkdir("<apps_root>/<TITLE_ID>/sce_sys", ...) to fail with ENOTDIR
 * before sceAppInstUtilAppInstallTitleDir() is ever called, while the daemon's
 * HTTP server continues starting normally.
 */

#define WKAL_SUPPRESS_MARKER "ps5-nano-store: suppressed duplicate shortcut\n"
#define WKAL_SUPPRESS_MARKER_PREFIX "ps5-nano-store:"
#define WKAL_SUPPRESS_LEGACY_PREFIX "ps5-nano-loader:"

typedef int (*wkal_suppress_uninstall_fn)(const char *title_id);

/* Returns 1 if title_id is exactly 9 uppercase ASCII alphanumeric chars. */
int wkal_suppress_valid_title_id(const char *title_id);

/* Suppress every comma-separated Title ID in csv_ids under apps_root.
 * If an existing directory is present for a target Title ID (e.g. installed
 * before this feature), uninstall_fn (when non-NULL) is invoked first and the
 * directory is removed safely without following symlinks before creating the
 * blocker file. Returns 0 if every target is suppressed, or -1 on any error. */
int wkal_suppress_apply(const char *apps_root,
                        const char *csv_ids,
                        const char *own_title_id,
                        wkal_suppress_uninstall_fn uninstall_fn);

/* Release blocker files for csv_ids under apps_root, removing each path ONLY
 * when it is a regular file starting with WKAL_SUPPRESS_MARKER_PREFIX.
 * Returns 0 on success or -1 on error. */
int wkal_suppress_release(const char *apps_root, const char *csv_ids);

#ifndef WKAL_APP_SUPPRESS_HOST_TEST
/* Default PS5 uninstall callback backed by libSceAppInstUtil. */
int wkal_suppress_ps5_uninstall(const char *title_id);
#endif

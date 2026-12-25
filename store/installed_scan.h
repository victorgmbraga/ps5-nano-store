#pragma once

#include <stddef.h>

#include "manager.h"

/* Inspect <apps_root>/<title_id>/sce_sys/{nano_meta.txt,param.json}.
 * Populates out->installed, out->legacy, out->profile_id, out->version,
 * out->title_id, out->app_name. Returns 0 on success (whether installed or not). */
int manager_scan_installed(const char *apps_root,
                           const char *title_id,
                           InstalledApp *out);

/* Inspect an installed shortcut (under apps_root) or native homebrew_zip
 * package (under homebrew_root) according to p->kind. */
int manager_scan_profile_installed(const char *apps_root,
                                   const char *homebrew_root,
                                   const ManagerProfile *p,
                                   InstalledApp *out);

/* Scan apps_root and homebrew_root for locally installed managed shortcuts
 * and native homebrew packages (used in offline mode before the online
 * manifest loads). Ignores unrelated retail PS5 titles.
 * Returns number of installed items written to out (up to max_items). */
size_t manager_scan_local_installed(const char *apps_root,
                                    const char *homebrew_root,
                                    InstalledApp *out,
                                    size_t max_items);

/* Write <apps_root>/<p->title_id>/sce_sys/nano_meta.txt after install/update.
 * Returns 0 on success, -1 on I/O error. */
int manager_write_meta(const char *apps_root,
                       const ManagerProfile *p,
                       const char *version);

/* Find a profile by id in manifest. Returns pointer or NULL. */
const ManagerProfile *manager_find_profile(const ManagerManifest *m, const char *id);

/* Return the effective release version string for a profile (profile-specific
 * version for multi-repo catalogs, falling back to manifest->version). */
const char *manager_profile_target_version(const ManagerManifest *m,
                                           const ManagerProfile *p);

/* Return 1 if an installed app should be updated to match profile p (legacy
 * install without metadata, version mismatch, or repo migration). */
int manager_profile_needs_update(const ManagerManifest *m,
                                 const ManagerProfile *p,
                                 const InstalledApp *inst);

/* Given a scanned InstalledApp for a Title ID, resolve which manifest profile
 * corresponds to it (exact profile_id match, then legacy app_name match, then
 * base profile with empty variant_of). Returns pointer or NULL. */
const ManagerProfile *manager_match_installed_variant(const ManagerManifest *m,
                                                      const InstalledApp *inst);

/* Build the queue of profile IDs for "Update all installed".
 * Scans every unique Title ID present in manifest, preserves the currently
 * installed variant for variant families (like WKKS00001), and appends every
 * installed app whose version differs from m->version (or all installed apps
 * if force != 0). Returns count queued. */
size_t manager_plan_update_all(const ManagerManifest *m,
                               const char *apps_root,
                               int force,
                               char out_ids[][48],
                               size_t max_ids);

size_t manager_plan_update_all_ex(const ManagerManifest *m,
                                  const char *apps_root,
                                  const char *homebrew_root,
                                  int force,
                                  char out_ids[][48],
                                  size_t max_ids);

/* Validate a user-selected batch of profile IDs before installing:
 * rejects empty lists, unknown IDs, duplicate IDs, and multiple profiles
 * targeting the same Title ID. Returns 0 if valid, -1 otherwise. */
int manager_validate_install_selection(const ManagerManifest *m,
                                       const char (*ids)[48],
                                       size_t count,
                                       char *err_buf,
                                       size_t err_cap);

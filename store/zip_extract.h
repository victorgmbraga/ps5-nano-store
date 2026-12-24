#pragma once

#include <stddef.h>

#include "manager.h"

/* Extract a verified PS5 homebrew .zip archive into dest_dir with 0777
 * permissions, validating paths, rejecting symlinks/zip-bombs, and checking
 * CRC-32 for every entry. Returns 0 on success, -1 on error. */
int manager_zip_extract_to_dir(const char *zip_path,
                               const char *dest_dir,
                               const char *zip_root,
                               char *err_buf,
                               size_t err_cap);

/* Stage-extract a verified native PS5 homebrew .zip package, verify
 * eboot.bin + sce_sys/param.json, write sce_sys/nano_meta.txt, and swap
 * atomically into <homebrew_root>/<p->title_id> with 0777 permissions.
 * Returns 0 on success, -1 on error (leaving any existing install intact). */
int manager_zip_install_homebrew(const char *zip_path,
                                 const char *homebrew_root,
                                 const ManagerProfile *p,
                                 const char *version,
                                 char *err_buf,
                                 size_t err_cap);

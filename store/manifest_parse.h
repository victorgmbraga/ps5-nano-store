#pragma once

#include <stddef.h>

#include "manager.h"

/* Parse and validate release manifest.json into out.
 * Returns 0 on success, -1 on error (with reason written to err_buf). */
int manager_manifest_parse(const char *json,
                           size_t json_len,
                           const char *allowed_url_prefix,
                           ManagerManifest *out,
                           char *err_buf,
                           size_t err_cap);

/* Merge optional ps5-nano-jb and ps5-nano-store manifests into a single
 * catalog, preserving per-profile version/tag/repo metadata and skipping
 * duplicate profile IDs. Returns 0 if at least one profile is present. */
int manager_manifest_merge(const ManagerManifest *jb,
                           const ManagerManifest *loader,
                           ManagerManifest *out);

/* Parse {"ids": ["a", "b"]} request body. Returns number of IDs parsed, or -1 on error. */
int manager_parse_ids_request(const char *json,
                              size_t json_len,
                              char out_ids[][48],
                              size_t max_ids);

/* Parse {"title_id": "WKFT00001"} request body. Returns 0 on success, -1 on error. */
int manager_parse_title_id_request(const char *json,
                                   size_t json_len,
                                   char out_tid[16]);

/* Parse optional {"force": true} request body. Returns 1 if force=true, 0 otherwise. */
int manager_parse_force_request(const char *json, size_t json_len);

/* Extract a JSON string value for a given key (e.g. "titleName" in param.json).
 * Returns 0 on success, -1 if not found or invalid. */
int manager_json_extract_string(const char *json,
                                size_t json_len,
                                const char *key,
                                char *out,
                                size_t out_cap);

/* Append a JSON-escaped string (without surrounding quotes) to dst. */
size_t manager_json_escape(const char *src, char *dst, size_t dst_cap);

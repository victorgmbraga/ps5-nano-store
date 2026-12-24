#pragma once

#include <stddef.h>
#include <stdint.h>

#ifndef MANAGER_PORT
#define MANAGER_PORT 18199
#endif

#ifndef MANAGER_THREAD_NAME
#define MANAGER_THREAD_NAME "wkmg.elf"
#endif

#ifndef MANAGER_REPO
#define MANAGER_REPO "victorgmbraga/ps5-nano-store"
#endif

#ifndef MANAGER_CATALOG_MANIFEST_URL
#define MANAGER_CATALOG_MANIFEST_URL \
    "https://github.com/" MANAGER_REPO "/releases/download/catalog/manifest.json"
#endif

#ifndef MANAGER_CATALOG_ICONS_URL
#define MANAGER_CATALOG_ICONS_URL \
    "https://github.com/" MANAGER_REPO "/releases/download/catalog/icons.json"
#endif

#ifndef MANAGER_MANIFEST_URL
#define MANAGER_MANIFEST_URL \
    "https://github.com/" MANAGER_REPO "/releases/latest/download/manifest.json"
#endif

#ifndef MANAGER_ALLOWED_URL_PREFIX
#define MANAGER_ALLOWED_URL_PREFIX \
    "https://github.com/" MANAGER_REPO "/releases/download/"
#endif

#ifndef MANAGER_JB_REPO
#define MANAGER_JB_REPO "victorgmbraga/ps5-nano-jb"
#endif

#ifndef MANAGER_JB_MANIFEST_URL
#define MANAGER_JB_MANIFEST_URL \
    "https://github.com/" MANAGER_JB_REPO "/releases/latest/download/manifest.json"
#endif

#ifndef MANAGER_JB_ALLOWED_URL_PREFIX
#define MANAGER_JB_ALLOWED_URL_PREFIX \
    "https://github.com/" MANAGER_JB_REPO "/releases/download/"
#endif

#define MANAGER_MAX_PROFILES 48
#define MANAGER_MAX_ELF_SIZE (32u * 1024u * 1024u)
#define MANAGER_MAX_ZIP_SIZE (256u * 1024u * 1024u)
#define MANAGER_MAX_MANIFEST_SIZE (512u * 1024u)
#define MANAGER_MAX_ICONS_SIZE (256u * 1024u)
#define MANAGER_TMP_DIR "/data/ps5_nano_store/tmp"
#define MANAGER_APPS_ROOT "/user/app"
#define MANAGER_HOMEBREW_ROOT "/data/homebrew"

typedef enum {
    MANAGER_KIND_SHORTCUT = 0,
    MANAGER_KIND_HOMEBREW_ZIP = 1
} ManagerProfileKind;

typedef struct {
    char id[48];
    ManagerProfileKind kind;
    char variant_of[48];
    char app_name[64];
    char author[64];
    char title_id[16];
    int port;
    char thread_name[32];
    char placement[16];
    int hide_after_launch;
    char summary[160];
    char elf[128];
    char sha256[65];
    size_t size;
    char url[320];
    char install_dir[160];
    char zip_root[64];
    char version[48];
    char tag[64];
    char repo[96];
} ManagerProfile;

typedef struct {
    int schema;
    char version[48];
    char tag[64];
    char repo[96];
    char jb_version[48];
    char jb_tag[64];
    char jb_repo[96];
    char generated_at[40];
    ManagerProfile profiles[MANAGER_MAX_PROFILES];
    size_t profile_count;
} ManagerManifest;

typedef struct {
    int installed;
    int legacy;
    ManagerProfileKind kind;
    char profile_id[48];
    char version[48];
    char title_id[16];
    char app_name[64];
    char repo[96];
    char sha256[65];
} InstalledApp;

typedef struct {
    char id[48];
    char app_name[64];
    char title_id[16];
    int ok;
    char message[160];
} ManagerJobResult;

typedef struct {
    int running;
    char action[24];
    char stage[24];
    size_t total;
    size_t completed;
    size_t failed;
    size_t current_index;
    char current_id[48];
    char current_name[64];
    size_t bytes_done;
    size_t bytes_total;
    char summary[192];
    ManagerJobResult results[MANAGER_MAX_PROFILES];
    size_t result_count;
} ManagerJobState;

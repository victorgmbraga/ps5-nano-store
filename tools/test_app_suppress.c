/* Host unit tests for src/app_suppress.c */

#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "app_suppress.h"

static char g_uninstalled[4][16];
static int g_uninstall_count = 0;

static int mock_uninstall(const char *tid) {
    if (g_uninstall_count < 4) {
        snprintf(g_uninstalled[g_uninstall_count], sizeof(g_uninstalled[0]), "%s", tid);
    }
    g_uninstall_count++;
    return 0;
}

static void write_file(const char *path, const char *content) {
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    assert(fwrite(content, 1, strlen(content), f) == strlen(content));
    assert(fclose(f) == 0);
}

static void test_title_id_validation(void) {
    assert(wkal_suppress_valid_title_id("FMGR88888") == 1);
    assert(wkal_suppress_valid_title_id("FAKE00000") == 1);
    assert(wkal_suppress_valid_title_id("NPXS40002") == 0);
    assert(wkal_suppress_valid_title_id("fmgr88888") == 0);
    assert(wkal_suppress_valid_title_id("FMGR8888") == 0);
    assert(wkal_suppress_valid_title_id("FMGR888888") == 0);
    assert(wkal_suppress_valid_title_id("../FMGR88") == 0);
    assert(wkal_suppress_valid_title_id(NULL) == 0);
}

static void test_apply_blocks_upstream_mkdir_and_releases(const char *root) {
    char apps[256];
    snprintf(apps, sizeof(apps), "%s/case1", root);
    assert(mkdir(apps, 0755) == 0);

    g_uninstall_count = 0;
    assert(wkal_suppress_apply(apps, "FMGR88888, FAKE00000", "WKFM00001", mock_uninstall) == 0);
    assert(g_uninstall_count == 0); /* Neither existed before */

    /* Upstream mkdir(<apps>/FMGR88888/sce_sys) MUST fail with ENOTDIR. */
    char sub[320];
    snprintf(sub, sizeof(sub), "%s/FMGR88888/sce_sys", apps);
    errno = 0;
    assert(mkdir(sub, 0755) == -1);
    assert(errno == ENOTDIR);

    snprintf(sub, sizeof(sub), "%s/FAKE00000/sce_sys", apps);
    errno = 0;
    assert(mkdir(sub, 0755) == -1);
    assert(errno == ENOTDIR);

    /* Idempotent re-apply succeeds without calling uninstall. */
    assert(wkal_suppress_apply(apps, "FMGR88888", "WKFM00001", mock_uninstall) == 0);
    assert(g_uninstall_count == 0);

    /* Release cleans up both current ps5-nano-store and legacy ps5-nano-loader marker files. */
    assert(wkal_suppress_release(apps, "FMGR88888,FAKE00000") == 0);
    struct stat st;
    char p1[320], p2[320];
    snprintf(p1, sizeof(p1), "%s/FMGR88888", apps);
    snprintf(p2, sizeof(p2), "%s/FAKE00000", apps);
    assert(lstat(p1, &st) != 0 && errno == ENOENT);
    assert(lstat(p2, &st) != 0 && errno == ENOENT);

    write_file(p1, "ps5-nano-loader: suppressed duplicate shortcut\n");
    assert(wkal_suppress_release(apps, "FMGR88888") == 0);
    assert(lstat(p1, &st) != 0 && errno == ENOENT);
}

static void test_replaces_existing_duplicate_dir(const char *root) {
    char apps[256], dir[320], scesys[360], param[400], outside[320], linkp[400];
    snprintf(apps, sizeof(apps), "%s/case2", root);
    snprintf(dir, sizeof(dir), "%s/FMGR88888", apps);
    snprintf(scesys, sizeof(scesys), "%s/sce_sys", dir);
    snprintf(param, sizeof(param), "%s/param.json", scesys);
    snprintf(outside, sizeof(outside), "%s/keep_me.txt", root);
    snprintf(linkp, sizeof(linkp), "%s/escape", scesys);

    assert(mkdir(apps, 0755) == 0);
    assert(mkdir(dir, 0755) == 0);
    assert(mkdir(scesys, 0755) == 0);
    write_file(param, "{\"titleId\":\"FMGR88888\"}\n");
    write_file(outside, "do not touch\n");
    assert(symlink(outside, linkp) == 0);

    g_uninstall_count = 0;
    assert(wkal_suppress_apply(apps, "FMGR88888", "WKFM00001", mock_uninstall) == 0);
    assert(g_uninstall_count == 1);
    assert(strcmp(g_uninstalled[0], "FMGR88888") == 0);

    /* FMGR88888 is now a regular marker file, and symlink target was untouched. */
    struct stat st;
    assert(lstat(dir, &st) == 0 && S_ISREG(st.st_mode));
    assert(lstat(outside, &st) == 0 && S_ISREG(st.st_mode));
}

static void test_safety_guards(const char *root) {
    char apps[256], own_dir[320], outside[320], sym_path[320], user_file[320], real_dir[320];
    snprintf(apps, sizeof(apps), "%s/case3", root);
    snprintf(own_dir, sizeof(own_dir), "%s/WKFM00001", apps);
    snprintf(outside, sizeof(outside), "%s/victim.txt", root);
    snprintf(sym_path, sizeof(sym_path), "%s/FMGR88888", apps);
    snprintf(user_file, sizeof(user_file), "%s/USER00001", apps);
    snprintf(real_dir, sizeof(real_dir), "%s/REAL00001", apps);

    assert(mkdir(apps, 0755) == 0);
    assert(mkdir(own_dir, 0755) == 0);
    write_file(outside, "victim\n");
    assert(symlink(outside, sym_path) == 0);
    write_file(user_file, "unrelated user data\n");
    assert(mkdir(real_dir, 0755) == 0);

    /* Cannot suppress own Title ID. */
    assert(wkal_suppress_apply(apps, "WKFM00001", "WKFM00001", mock_uninstall) == -1);
    struct stat st;
    assert(lstat(own_dir, &st) == 0 && S_ISDIR(st.st_mode));

    /* Refuses to touch or follow a symlink at <apps>/FMGR88888. */
    assert(wkal_suppress_apply(apps, "FMGR88888", "WKFM00001", mock_uninstall) == -1);
    assert(lstat(sym_path, &st) == 0 && S_ISLNK(st.st_mode));
    assert(lstat(outside, &st) == 0 && S_ISREG(st.st_mode));

    /* Release must NOT remove unrelated regular files, symlinks (even to a genuine
     * marker file), or directories. */
    char marker_target[320], marker_sym[320];
    snprintf(marker_target, sizeof(marker_target), "%s/real_marker.txt", root);
    snprintf(marker_sym, sizeof(marker_sym), "%s/SYMK00001", apps);
    write_file(marker_target, WKAL_SUPPRESS_MARKER);
    assert(symlink(marker_target, marker_sym) == 0);
    assert(wkal_suppress_release(apps, "USER00001,REAL00001,FMGR88888,SYMK00001") == 0);
    assert(lstat(user_file, &st) == 0 && S_ISREG(st.st_mode));
    assert(lstat(real_dir, &st) == 0 && S_ISDIR(st.st_mode));
    assert(lstat(sym_path, &st) == 0 && S_ISLNK(st.st_mode));
    assert(lstat(marker_sym, &st) == 0 && S_ISLNK(st.st_mode));
    assert(lstat(marker_target, &st) == 0 && S_ISREG(st.st_mode));

    /* Refuses symlinked apps_root directory (with or without trailing slash). */
    char root_link[256], root_link_slash[260];
    snprintf(root_link, sizeof(root_link), "%s/apps_link", root);
    snprintf(root_link_slash, sizeof(root_link_slash), "%s/", root_link);
    assert(symlink(apps, root_link) == 0);
    assert(wkal_suppress_apply(root_link, "FAKE00000", "WKFM00001", mock_uninstall) == -1);
    assert(wkal_suppress_release(root_link, "FAKE00000") == -1);
    assert(wkal_suppress_apply(root_link_slash, "FAKE00000", "WKFM00001", mock_uninstall) == -1);
    assert(wkal_suppress_release(root_link_slash, "FAKE00000") == -1);
}

int main(int argc, char **argv) {
    assert(argc == 2 && argv[1] && argv[1][0] != '\0');
    const char *root = argv[1];

    test_title_id_validation();
    test_apply_blocks_upstream_mkdir_and_releases(root);
    test_replaces_existing_duplicate_dir(root);
    test_safety_guards(root);

    printf("app_suppress host unit tests passed.\n");
    return 0;
}

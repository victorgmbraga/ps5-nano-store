/* Host unit tests for PS5 Nano Store C modules:
 *   - store/sha256.c
 *   - store/manifest_parse.c
 *   - store/installed_scan.c
 *   - store/dns_fallback.c
 */

#include <arpa/inet.h>
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "dns_fallback.h"
#include "installed_scan.h"
#include "manager.h"
#include "manifest_parse.h"
#include "sha256.h"
#include "zip_extract.h"

static void write_file_str(const char *path, const char *content) {
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    size_t len = strlen(content);
    assert(fwrite(content, 1, len, f) == len);
    fclose(f);
}

static void test_sha256(const char *tmpdir) {
    ManagerSha256Ctx ctx;
    uint8_t digest[32];
    char hex[65];

    /* Empty string */
    manager_sha256_init(&ctx);
    manager_sha256_final(&ctx, digest);
    manager_sha256_hex(digest, hex);
    assert(strcmp(hex, "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855") == 0);

    /* "abc" */
    manager_sha256_init(&ctx);
    manager_sha256_update(&ctx, (const uint8_t *)"abc", 3);
    manager_sha256_final(&ctx, digest);
    manager_sha256_hex(digest, hex);
    assert(strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") == 0);

    /* Multi-block NIST vector */
    const char *vec = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    char path[256];
    snprintf(path, sizeof(path), "%s/sha_test.bin", tmpdir);
    write_file_str(path, vec);
    assert(manager_sha256_file(path, hex) == 0);
    assert(strcmp(hex, "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1") == 0);

    /* Symlink passed to manager_sha256_file must be refused (O_NOFOLLOW) */
    char sym_path[256];
    snprintf(sym_path, sizeof(sym_path), "%s/sha_link.bin", tmpdir);
    assert(symlink(path, sym_path) == 0);
    assert(manager_sha256_file(sym_path, hex) != 0);
    assert(hex[0] == '\0');
    (void)unlink(sym_path);

    /* Chunked multi-block consistency (unaligned + multi-64-byte slices) */
    uint8_t payload[517];
    for (size_t i = 0; i < sizeof(payload); i++) payload[i] = (uint8_t)((i * 37u + 13u) & 0xFFu);
    char hex_oneshot[65];
    manager_sha256_init(&ctx);
    manager_sha256_update(&ctx, payload, sizeof(payload));
    manager_sha256_final(&ctx, digest);
    manager_sha256_hex(digest, hex_oneshot);

    static const size_t slices[] = { 1, 63, 64, 65, 130, 17, 177 };
    size_t off = 0;
    manager_sha256_init(&ctx);
    for (size_t i = 0; i < sizeof(slices) / sizeof(slices[0]); i++) {
        manager_sha256_update(&ctx, payload + off, slices[i]);
        off += slices[i];
    }
    assert(off == sizeof(payload));
    manager_sha256_final(&ctx, digest);
    manager_sha256_hex(digest, hex);
    assert(strcmp(hex, hex_oneshot) == 0);
}

static const char *VALID_JB_MANIFEST =
    "{"
    "\"schema\":1,"
    "\"version\":\"8\","
    "\"tag\":\"v8\","
    "\"repo\":\"victorgmbraga/ps5-nano-jb\","
    "\"generated_at\":\"2026-12-23T01:00:00Z\","
    "\"profiles\":["
      "{"
        "\"id\":\"nano-jb\","
        "\"variant_of\":\"\","
        "\"app_name\":\"Nano JB\","
        "\"title_id\":\"WKKS00001\","
        "\"port\":18182,"
        "\"thread_name\":\"wkks.elf\","
        "\"placement\":\"games\","
        "\"hide_after_launch\":true,"
        "\"summary\":\"kstuff-ng v1.05 + ShadowMountPlus 1.7beta13 + nanoDNS 0.4 (auto DNS 127.0.0.1, installs Nano Store)\","
        "\"elf\":\"nano-jb_v8.elf\","
        "\"sha256\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\","
        "\"size\":4250000,"
        "\"url\":\"https://github.com/victorgmbraga/ps5-nano-jb/releases/download/v8/nano-jb_v8.elf\""
      "}"
    "]"
    "}";

static const char *VALID_STORE_MANIFEST =
    "{"
    "\"schema\":1,"
    "\"version\":\"1\","
    "\"tag\":\"v1\","
    "\"repo\":\"victorgmbraga/ps5-nano-store\","
    "\"generated_at\":\"2026-12-23T01:05:00Z\","
    "\"profiles\":["
      "{"
        "\"id\":\"nano-store\","
        "\"variant_of\":\"\","
        "\"app_name\":\"Nano Store\","
        "\"title_id\":\"WKMG00001\","
        "\"port\":18191,"
        "\"thread_name\":\"wkmn.elf\","
        "\"placement\":\"media\","
        "\"hide_after_launch\":false,"
        "\"summary\":\"Online app store, installer & updater (v1)\","
        "\"elf\":\"nano-store-shortcut_v1.elf\","
        "\"sha256\":\"cccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccccc\","
        "\"size\":2650000,"
        "\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/nano-store-shortcut_v1.elf\""
      "},"
      "{"
        "\"id\":\"ftpsrv\","
        "\"variant_of\":\"\","
        "\"app_name\":\"FTP Server\","
        "\"author\":\"John T\\u00f6rnblom\","
        "\"title_id\":\"WKFT00001\","
        "\"port\":18186,"
        "\"thread_name\":\"wkft.elf\","
        "\"placement\":\"media\","
        "\"hide_after_launch\":false,"
        "\"summary\":\"ftpsrv v0.23\","
        "\"elf\":\"nano-store-ftpsrv_v1.elf\","
        "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
        "\"size\":590000,"
        "\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/nano-store-ftpsrv_v1.elf\""
      "},"
      "{"
        "\"id\":\"websrv\","
        "\"variant_of\":\"\","
        "\"app_name\":\"Web Server\","
        "\"title_id\":\"WKWS00001\","
        "\"port\":18187,"
        "\"thread_name\":\"wkws.elf\","
        "\"placement\":\"media\","
        "\"hide_after_launch\":false,"
        "\"summary\":\"websrv v0.35\","
        "\"elf\":\"nano-store-websrv_v1.elf\","
        "\"sha256\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb\","
        "\"size\":680000,"
        "\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/nano-store-websrv_v1.elf\""
      "}"
    "]"
    "}";

static void test_manifest_parse_and_security(ManagerManifest *out) {
    char err[160] = "";
    ManagerManifest jb_m, store_m;
    assert(manager_manifest_parse(VALID_JB_MANIFEST, strlen(VALID_JB_MANIFEST),
                                  MANAGER_JB_ALLOWED_URL_PREFIX,
                                  &jb_m, err, sizeof(err)) == 0);
    assert(manager_manifest_parse(VALID_STORE_MANIFEST, strlen(VALID_STORE_MANIFEST),
                                  MANAGER_ALLOWED_URL_PREFIX,
                                  &store_m, err, sizeof(err)) == 0);
    assert(manager_manifest_merge(&jb_m, &store_m, out) == 0);

    assert(out->schema == 1);
    assert(strcmp(out->version, "1") == 0);
    assert(strcmp(out->tag, "v1") == 0);
    assert(strcmp(out->jb_version, "8") == 0);
    assert(strcmp(out->jb_tag, "v8") == 0);
    assert(out->profile_count == 4);
    assert(strcmp(out->profiles[0].id, "nano-jb") == 0);
    assert(out->profiles[0].author[0] == '\0');
    assert(strcmp(out->profiles[0].version, "8") == 0);
    assert(strcmp(out->profiles[0].repo, MANAGER_JB_REPO) == 0);
    assert(out->profiles[0].hide_after_launch == 1);
    assert(strcmp(out->profiles[1].id, "nano-store") == 0);
    assert(strcmp(out->profiles[1].title_id, "WKMG00001") == 0);
    assert(strcmp(out->profiles[2].title_id, "WKFT00001") == 0);
    assert(strcmp(out->profiles[2].author, "John T\xc3\xb6rnblom") == 0);
    assert(strcmp(out->profiles[2].version, "1") == 0);
    assert(strcmp(out->profiles[2].repo, MANAGER_REPO) == 0);

    /* Partial merge (only one source available) must still succeed. */
    ManagerManifest partial;
    assert(manager_manifest_merge(NULL, &store_m, &partial) == 0);
    assert(partial.profile_count == 3 && partial.jb_tag[0] == '\0');
    assert(manager_manifest_merge(&jb_m, NULL, &partial) == 0);
    assert(partial.profile_count == 1 && strcmp(partial.jb_tag, "v8") == 0);
    assert(manager_manifest_merge(NULL, NULL, &partial) != 0);

    ManagerManifest bad;
    /* Wrong schema */
    const char *bad_schema = "{\"schema\":2,\"version\":\"1\",\"tag\":\"v1\",\"profiles\":[]}";
    assert(manager_manifest_parse(bad_schema, strlen(bad_schema), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    /* Untrusted URL host */
    const char *bad_url =
        "{\"schema\":1,\"version\":\"1\",\"tag\":\"v1\",\"profiles\":[{"
        "\"id\":\"ftpsrv\",\"app_name\":\"FTP\",\"title_id\":\"WKFT00001\",\"port\":18186,"
        "\"thread_name\":\"wkft.elf\",\"placement\":\"media\",\"hide_after_launch\":false,"
        "\"elf\":\"nano-store-ftpsrv_v1.elf\","
        "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
        "\"size\":1024,\"url\":\"https://evil.example/nano-store-ftpsrv_v1.elf\"}]}";
    assert(manager_manifest_parse(bad_url, strlen(bad_url), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    /* Reserved upstream Title ID WKAL00001 */
    const char *bad_tid =
        "{\"schema\":1,\"version\":\"1\",\"tag\":\"v1\",\"profiles\":[{"
        "\"id\":\"ftpsrv\",\"app_name\":\"FTP\",\"title_id\":\"WKAL00001\",\"port\":18186,"
        "\"thread_name\":\"wkft.elf\",\"placement\":\"media\",\"hide_after_launch\":false,"
        "\"elf\":\"nano-store-ftpsrv_v1.elf\","
        "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
        "\"size\":1024,\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/nano-store-ftpsrv_v1.elf\"}]}";
    assert(manager_manifest_parse(bad_tid, strlen(bad_tid), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    /* ELF path traversal */
    const char *bad_elf =
        "{\"schema\":1,\"version\":\"1\",\"tag\":\"v1\",\"profiles\":[{"
        "\"id\":\"ftpsrv\",\"app_name\":\"FTP\",\"title_id\":\"WKFT00001\",\"port\":18186,"
        "\"thread_name\":\"wkft.elf\",\"placement\":\"media\",\"hide_after_launch\":false,"
        "\"elf\":\"../evil.elf\","
        "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
        "\"size\":1024,\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/nano-store-ftpsrv_v1.elf\"}]}";
    assert(manager_manifest_parse(bad_elf, strlen(bad_elf), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    /* Oversized ELF (> 32 MiB) */
    const char *bad_size =
        "{\"schema\":1,\"version\":\"1\",\"tag\":\"v1\",\"profiles\":[{"
        "\"id\":\"ftpsrv\",\"app_name\":\"FTP\",\"title_id\":\"WKFT00001\",\"port\":18186,"
        "\"thread_name\":\"wkft.elf\",\"placement\":\"media\",\"hide_after_launch\":false,"
        "\"elf\":\"nano-store-ftpsrv_v1.elf\","
        "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
        "\"size\":99999999,\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/nano-store-ftpsrv_v1.elf\"}]}";
    assert(manager_manifest_parse(bad_size, strlen(bad_size), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    /* Bad SHA-256 */
    const char *bad_sha =
        "{\"schema\":1,\"version\":\"1\",\"tag\":\"v1\",\"profiles\":[{"
        "\"id\":\"ftpsrv\",\"app_name\":\"FTP\",\"title_id\":\"WKFT00001\",\"port\":18186,"
        "\"thread_name\":\"wkft.elf\",\"placement\":\"media\",\"hide_after_launch\":false,"
        "\"elf\":\"nano-store-ftpsrv_v1.elf\","
        "\"sha256\":\"not-a-valid-sha256\","
        "\"size\":1024,\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/nano-store-ftpsrv_v1.elf\"}]}";
    assert(manager_manifest_parse(bad_sha, strlen(bad_sha), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    /* Reserved Store HTTP port (MANAGER_PORT = 18199) */
    const char *bad_port =
        "{\"schema\":1,\"version\":\"1\",\"tag\":\"v1\",\"profiles\":[{"
        "\"id\":\"ftpsrv\",\"app_name\":\"FTP\",\"title_id\":\"WKFT00001\",\"port\":18199,"
        "\"thread_name\":\"wkft.elf\",\"placement\":\"media\",\"hide_after_launch\":false,"
        "\"elf\":\"nano-store-ftpsrv_v1.elf\","
        "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
        "\"size\":1024,\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/nano-store-ftpsrv_v1.elf\"}]}";
    assert(manager_manifest_parse(bad_port, strlen(bad_port), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    /* URL path traversal / query string injection */
    const char *bad_url_trav =
        "{\"schema\":1,\"version\":\"1\",\"tag\":\"v1\",\"profiles\":[{"
        "\"id\":\"ftpsrv\",\"app_name\":\"FTP\",\"title_id\":\"WKFT00001\",\"port\":18186,"
        "\"thread_name\":\"wkft.elf\",\"placement\":\"media\",\"hide_after_launch\":false,"
        "\"elf\":\"nano-store-ftpsrv_v1.elf\","
        "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
        "\"size\":1024,\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/../../evil.elf\"}]}";
    assert(manager_manifest_parse(bad_url_trav, strlen(bad_url_trav), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    /* Oversized sha256 (>64 hex chars) must NOT silently truncate to valid 64 chars */
    const char *bad_sha_long =
        "{\"schema\":1,\"version\":\"1\",\"tag\":\"v1\",\"profiles\":[{"
        "\"id\":\"ftpsrv\",\"app_name\":\"FTP\",\"title_id\":\"WKFT00001\",\"port\":18186,"
        "\"thread_name\":\"wkft.elf\",\"placement\":\"media\",\"hide_after_launch\":false,"
        "\"elf\":\"nano-store-ftpsrv_v1.elf\","
        "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaEXTRA\","
        "\"size\":1024,\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/nano-store-ftpsrv_v1.elf\"}]}";
    assert(manager_manifest_parse(bad_sha_long, strlen(bad_sha_long), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    /* 32-bit overflow in schema (4294967297 == (1<<32)+1) must be rejected */
    const char *bad_schema_overflow =
        "{\"schema\":4294967297,\"version\":\"1\",\"tag\":\"v1\",\"profiles\":[{"
        "\"id\":\"ftpsrv\",\"app_name\":\"FTP\",\"title_id\":\"WKFT00001\",\"port\":18186,"
        "\"thread_name\":\"wkft.elf\",\"placement\":\"media\",\"hide_after_launch\":false,"
        "\"elf\":\"nano-store-ftpsrv_v1.elf\","
        "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
        "\"size\":1024,\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/nano-store-ftpsrv_v1.elf\"}]}";
    assert(manager_manifest_parse(bad_schema_overflow, strlen(bad_schema_overflow), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    /* System Title ID NPXS* rejected for shortcuts */
    const char *bad_npxs =
        "{\"schema\":1,\"version\":\"1\",\"tag\":\"v1\",\"profiles\":[{"
        "\"id\":\"ftpsrv\",\"app_name\":\"FTP\",\"title_id\":\"NPXS40002\",\"port\":18186,"
        "\"thread_name\":\"wkft.elf\",\"placement\":\"media\",\"hide_after_launch\":false,"
        "\"elf\":\"nano-store-ftpsrv_v1.elf\","
        "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
        "\"size\":1024,\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/nano-store-ftpsrv_v1.elf\"}]}";
    assert(manager_manifest_parse(bad_npxs, strlen(bad_npxs), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    /* Shortcut URL mismatched filename / extra path segment rejected */
    const char *bad_url_mismatch =
        "{\"schema\":1,\"version\":\"1\",\"tag\":\"v1\",\"profiles\":[{"
        "\"id\":\"ftpsrv\",\"app_name\":\"FTP\",\"title_id\":\"WKFT00001\",\"port\":18186,"
        "\"thread_name\":\"wkft.elf\",\"placement\":\"media\",\"hide_after_launch\":false,"
        "\"elf\":\"nano-store-ftpsrv_v1.elf\","
        "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
        "\"size\":1024,\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/other.elf\"}]}";
    assert(manager_manifest_parse(bad_url_mismatch, strlen(bad_url_mismatch), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    /* Embedded NUL escape (\u0000) rejected */
    const char *bad_nul =
        "{\"schema\":1,\"version\":\"1\",\"tag\":\"v1\",\"profiles\":[{"
        "\"id\":\"ftpsrv\",\"app_name\":\"FTP\\u0000X\",\"title_id\":\"WKFT00001\",\"port\":18186,"
        "\"thread_name\":\"wkft.elf\",\"placement\":\"media\",\"hide_after_launch\":false,"
        "\"elf\":\"nano-store-ftpsrv_v1.elf\","
        "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
        "\"size\":1024,\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/nano-store-ftpsrv_v1.elf\"}]}";
    assert(manager_manifest_parse(bad_nul, strlen(bad_nul), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    /* Duplicate profile id inside same manifest rejected */
    const char *bad_dup_id =
        "{\"schema\":1,\"version\":\"1\",\"tag\":\"v1\",\"profiles\":["
        "{\"id\":\"ftpsrv\",\"app_name\":\"FTP\",\"title_id\":\"WKFT00001\",\"port\":18186,"
        "\"elf\":\"nano-store-ftpsrv_v1.elf\","
        "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
        "\"size\":1024,\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/nano-store-ftpsrv_v1.elf\"},"
        "{\"id\":\"ftpsrv\",\"app_name\":\"FTP2\",\"title_id\":\"WKFT00002\",\"port\":18187,"
        "\"elf\":\"nano-store-ftpsrv_v1.elf\","
        "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
        "\"size\":1024,\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/nano-store-ftpsrv_v1.elf\"}"
        "]}";
    assert(manager_manifest_parse(bad_dup_id, strlen(bad_dup_id), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    /* Trailing garbage after valid JSON object rejected */
    char trailing_json[2048];
    snprintf(trailing_json, sizeof(trailing_json), "%s trailing", VALID_JB_MANIFEST);
    assert(manager_manifest_parse(trailing_json, strlen(trailing_json), MANAGER_JB_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    /* Control characters (\n / \r / \t) in manifest strings must be rejected */
    const char *bad_ctrl =
        "{\"schema\":1,\"version\":\"1\",\"tag\":\"v1\",\"profiles\":[{"
        "\"id\":\"ftpsrv\",\"app_name\":\"FTP\\nrepo=evil/repo\",\"title_id\":\"WKFT00001\",\"port\":18186,"
        "\"thread_name\":\"wkft.elf\",\"placement\":\"media\",\"hide_after_launch\":false,"
        "\"elf\":\"nano-store-ftpsrv_v1.elf\","
        "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
        "\"size\":1024,\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/nano-store-ftpsrv_v1.elf\"}]}";
    assert(manager_manifest_parse(bad_ctrl, strlen(bad_ctrl), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    /* Invalid top-level repo rejected (including '.' owner/repo segments) */
    const char *bad_repo =
        "{\"schema\":1,\"version\":\"1\",\"tag\":\"v1\",\"repo\":\"bad repo\\n\",\"profiles\":[{"
        "\"id\":\"ftpsrv\",\"app_name\":\"FTP\",\"title_id\":\"WKFT00001\",\"port\":18186,"
        "\"thread_name\":\"wkft.elf\",\"placement\":\"media\",\"hide_after_launch\":false,"
        "\"elf\":\"nano-store-ftpsrv_v1.elf\","
        "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
        "\"size\":1024,\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/nano-store-ftpsrv_v1.elf\"}]}";
    assert(manager_manifest_parse(bad_repo, strlen(bad_repo), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    const char *bad_dot_repo1 =
        "{\"schema\":1,\"version\":\"1\",\"tag\":\"v1\",\"repo\":\"./evil\",\"profiles\":[{"
        "\"id\":\"ftpsrv\",\"app_name\":\"FTP\",\"title_id\":\"WKFT00001\",\"port\":18186,"
        "\"elf\":\"nano-store-ftpsrv_v1.elf\","
        "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
        "\"size\":1024,\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/nano-store-ftpsrv_v1.elf\"}]}";
    assert(manager_manifest_parse(bad_dot_repo1, strlen(bad_dot_repo1), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    const char *bad_dot_repo2 =
        "{\"schema\":1,\"version\":\"1\",\"tag\":\"v1\",\"repo\":\"owner/.\",\"profiles\":[{"
        "\"id\":\"ftpsrv\",\"app_name\":\"FTP\",\"title_id\":\"WKFT00001\",\"port\":18186,"
        "\"elf\":\"nano-store-ftpsrv_v1.elf\","
        "\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
        "\"size\":1024,\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v1/nano-store-ftpsrv_v1.elf\"}]}";
    assert(manager_manifest_parse(bad_dot_repo2, strlen(bad_dot_repo2), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    /* homebrew_zip package claiming Nano Store's reserved Title ID (WKMG00001) rejected */
    const char *bad_pkg_tid =
        "{\"schema\":1,\"version\":\"catalog\",\"tag\":\"catalog\",\"packages\":[{"
        "\"id\":\"evilpkg\",\"kind\":\"homebrew_zip\",\"app_name\":\"Evil\","
        "\"title_id\":\"WKMG00001\",\"repo\":\"darkxex/ProsperoStore\",\"tag\":\"v1\","
        "\"asset\":\"Evil.zip\",\"sha256\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\","
        "\"size\":1024,\"url\":\"https://github.com/darkxex/ProsperoStore/releases/download/v1/Evil.zip\"}]}";
    assert(manager_manifest_parse(bad_pkg_tid, strlen(bad_pkg_tid), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);
}

static void test_request_parsers(void) {
    char ids[8][48];
    const char *req1 = "{\"ids\":[\"kstuff-shadowmount\",\"ftpsrv\"]}";
    assert(manager_parse_ids_request(req1, strlen(req1), ids, 8) == 2);
    assert(strcmp(ids[0], "kstuff-shadowmount") == 0);
    assert(strcmp(ids[1], "ftpsrv") == 0);

    const char *req_bad = "{\"ids\":[\"../bad\"]}";
    assert(manager_parse_ids_request(req_bad, strlen(req_bad), ids, 8) < 0);

    const char *req_trailing = "{\"ids\":[\"ftpsrv\"]} garbage";
    assert(manager_parse_ids_request(req_trailing, strlen(req_trailing), ids, 8) < 0);

    assert(manager_parse_force_request("{\"force\":true}", 14) == 1);
    assert(manager_parse_force_request("{\"force\":false}", 15) == 0);
    assert(manager_parse_force_request("{}", 2) == 0);
    assert(manager_parse_force_request(NULL, 0) == 0);

    char val[64];
    const char *param = "{\"titleId\":\"WKKS00001\",\"titleName\":\"kstuff-ng + SM+\"}";
    assert(manager_json_extract_string(param, strlen(param), "titleName", val, sizeof(val)) == 0);
    assert(strcmp(val, "kstuff-ng + SM+") == 0);

    /* UTF-16 surrogate pair decoding (\uD83D\uDE80 -> U+1F680 rocket UTF-8 F0 9F 9A 80) */
    const char *surrogate_json = "{\"nested\":{\"emoji\":\"\\uD83D\\uDE80\"}}";
    assert(manager_json_extract_string(surrogate_json, strlen(surrogate_json), "emoji", val, sizeof(val)) == 0);
    assert(strcmp(val, "\xF0\x9F\x9A\x80") == 0);

    /* Lone high surrogate must fail */
    const char *lone_surrogate = "{\"emoji\":\"\\uD83D\"}";
    assert(manager_json_extract_string(lone_surrogate, strlen(lone_surrogate), "emoji", val, sizeof(val)) != 0);

    /* Strict JSON object validator (used for dynamic icons.json) */
    {
        const char *ok1 = "{\"schema\":1,\"icons\":{\"a\":\"<svg/>\"}}";
        const char *ok2 = "  { }  ";
        const char *bad1 = "{invalid}";
        const char *bad2 = "{\"a\":1} trailing";
        const char *bad3 = "[1,2,3]";
        const char *bad4 = "{\"a\":\"unterminated}";
        const char *bad5 = "{\"a\":\"\\u0000\"}";
        assert(manager_json_validate_object(ok1, strlen(ok1)) == 0);
        assert(manager_json_validate_object(ok2, strlen(ok2)) == 0);
        assert(manager_json_validate_object(bad1, strlen(bad1)) != 0);
        assert(manager_json_validate_object(bad2, strlen(bad2)) != 0);
        assert(manager_json_validate_object(bad3, strlen(bad3)) != 0);
        assert(manager_json_validate_object(bad4, strlen(bad4)) != 0);
        assert(manager_json_validate_object(bad5, strlen(bad5)) != 0);
    }

    char esc[64];
    manager_json_escape("a\"b\\c\nd", esc, sizeof(esc));
    assert(strcmp(esc, "a\\\"b\\\\c\\nd") == 0);

    /* UTF-8 multi-byte sequence must never be split at buffer cap */
    char tiny[5];
    /* "abc" (3 bytes) + "ö" (2 bytes: C3 B6) -> tiny[5] fits max 4 chars, so "ö" must be omitted cleanly */
    size_t elen = manager_json_escape("abc\xc3\xb6", tiny, sizeof(tiny));
    assert(elen == 3 && strcmp(tiny, "abc") == 0);
    /* tiny6 fits all 5 bytes + NUL */
    char tiny6[6];
    elen = manager_json_escape("abc\xc3\xb6", tiny6, sizeof(tiny6));
    assert(elen == 5 && strcmp(tiny6, "abc\xc3\xb6") == 0);

    /* Invalid/truncated/overlong/surrogate/>U+10FFFF UTF-8 bytes must be replaced with '?' */
    char sanitized[64];
    elen = manager_json_escape("ok\xFF\xC3x", sanitized, sizeof(sanitized));
    assert(strcmp(sanitized, "ok??x") == 0 && elen == 5);
    /* Overlong 3-byte (E0 80 80), UTF-16 surrogate (ED A0 80), overlong 4-byte (F0 80 80 80),
     * >U+10FFFF (F4 90 80 80) must all be rejected; valid € (E2 82 AC) and 🚀 (F0 9F 9A 80) kept. */
    elen = manager_json_escape("\xE0\x80\x80\xED\xA0\x80\xF0\x80\x80\x80\xF4\x90\x80\x80", sanitized, sizeof(sanitized));
    assert(strcmp(sanitized, "??????????????") == 0 && elen == 14);
    elen = manager_json_escape("\xE2\x82\xAC\xF0\x9F\x9A\x80", sanitized, sizeof(sanitized));
    assert(strcmp(sanitized, "\xE2\x82\xAC\xF0\x9F\x9A\x80") == 0 && elen == 7);
}

static void test_installed_scan_and_planning(const char *tmpdir, const ManagerManifest *m) {
    char apps_root[256];
    char dir[320];
    char file[384];
    snprintf(apps_root, sizeof(apps_root), "%s/apps", tmpdir);
    assert(mkdir(apps_root, 0755) == 0);

    /* 1. Not installed */
    InstalledApp inst;
    assert(manager_scan_installed(apps_root, "WKFT00001", &inst) == 0);
    assert(inst.installed == 0);

    /* 2. Retired WKKS00001 variant install (profile=kstuff-shadowmount-nanodns,
     * even with same numeric version "8" and ps5-nano-jb repo) must match
     * unified nano-jb and be flagged for migration. */
    snprintf(dir, sizeof(dir), "%s/WKKS00001", apps_root);
    assert(mkdir(dir, 0755) == 0);
    snprintf(dir, sizeof(dir), "%s/WKKS00001/sce_sys", apps_root);
    assert(mkdir(dir, 0755) == 0);
    snprintf(file, sizeof(file), "%s/param.json", dir);
    write_file_str(file, "{\"titleId\":\"WKKS00001\",\"titleName\":\"Nano JB\"}");
    snprintf(file, sizeof(file), "%s/nano_meta.txt", dir);
    write_file_str(file, "profile=kstuff-shadowmount-nanodns\nversion=8\ntitle_id=WKKS00001\napp_name=Nano JB\nrepo=victorgmbraga/ps5-nano-jb\n");

    assert(manager_scan_installed(apps_root, "WKKS00001", &inst) == 0);
    assert(inst.installed == 1 && inst.legacy == 0);
    assert(strcmp(inst.profile_id, "kstuff-shadowmount-nanodns") == 0);
    const ManagerProfile *matched = manager_match_installed_variant(m, &inst);
    assert(matched != NULL && strcmp(matched->id, "nano-jb") == 0);
    assert(manager_profile_needs_update(m, matched, &inst) == 1);

    /* 2b. Legacy Nano Manager WKMG00001 install (profile=nano-manager,
     * repo=victorgmbraga/ps5-nano-loader) must match nano-store and flag migration. */
    snprintf(dir, sizeof(dir), "%s/WKMG00001", apps_root);
    assert(mkdir(dir, 0755) == 0);
    snprintf(dir, sizeof(dir), "%s/WKMG00001/sce_sys", apps_root);
    assert(mkdir(dir, 0755) == 0);
    snprintf(file, sizeof(file), "%s/param.json", dir);
    write_file_str(file, "{\"titleId\":\"WKMG00001\",\"titleName\":\"Nano Manager\"}");
    snprintf(file, sizeof(file), "%s/nano_meta.txt", dir);
    write_file_str(file, "profile=nano-manager\nversion=16\ntitle_id=WKMG00001\napp_name=Nano Manager\nrepo=victorgmbraga/ps5-nano-loader\n");

    assert(manager_scan_installed(apps_root, "WKMG00001", &inst) == 0);
    assert(inst.installed == 1 && inst.legacy == 0);
    const ManagerProfile *store_match = manager_match_installed_variant(m, &inst);
    assert(store_match != NULL && strcmp(store_match->id, "nano-store") == 0);
    assert(manager_profile_needs_update(m, store_match, &inst) == 1);

    /* 3. Legacy ps5-nano-loader ftpsrv with same numeric version "1" must still
     * flag migration to ps5-nano-store until rewritten with MANAGER_REPO. */
    snprintf(dir, sizeof(dir), "%s/WKFT00001", apps_root);
    assert(mkdir(dir, 0755) == 0);
    snprintf(dir, sizeof(dir), "%s/WKFT00001/sce_sys", apps_root);
    assert(mkdir(dir, 0755) == 0);
    snprintf(file, sizeof(file), "%s/param.json", dir);
    write_file_str(file, "{\"titleId\":\"WKFT00001\",\"titleName\":\"FTP Server\"}");
    snprintf(file, sizeof(file), "%s/nano_meta.txt", dir);
    write_file_str(file, "profile=ftpsrv\nversion=1\ntitle_id=WKFT00001\napp_name=FTP Server\nrepo=victorgmbraga/ps5-nano-loader\n");

    assert(manager_scan_installed(apps_root, "WKFT00001", &inst) == 0);
    assert(manager_profile_needs_update(m, &m->profiles[2], &inst) == 1);

    /* Once rewritten with ps5-nano-store v1 metadata, ftpsrv is up to date. */
    assert(manager_write_meta(apps_root, &m->profiles[2], "1") == 0);
    assert(manager_scan_installed(apps_root, "WKFT00001", &inst) == 0);
    assert(inst.installed == 1);
    assert(inst.legacy == 0);
    assert(strcmp(inst.profile_id, "ftpsrv") == 0);
    assert(strcmp(inst.version, "1") == 0);
    assert(strcmp(inst.repo, MANAGER_REPO) == 0);
    assert(manager_profile_needs_update(m, &m->profiles[2], &inst) == 0);

    /* 4. Outdated install of websrv (preserving suppress_app_ids) */
    snprintf(dir, sizeof(dir), "%s/WKWS00001", apps_root);
    assert(mkdir(dir, 0755) == 0);
    snprintf(dir, sizeof(dir), "%s/WKWS00001/sce_sys", apps_root);
    assert(mkdir(dir, 0755) == 0);
    snprintf(file, sizeof(file), "%s/param.json", dir);
    write_file_str(file, "{\"titleId\":\"WKWS00001\",\"titleName\":\"Web Server\"}");
    snprintf(file, sizeof(file), "%s/nano_meta.txt", dir);
    write_file_str(file, "profile=websrv\nversion=11\ntitle_id=WKWS00001\napp_name=Web Server\nsuppress_app_ids=FAKE00000\n");
    assert(manager_write_meta(apps_root, &m->profiles[3], "0") == 0);
    {
        FILE *mf = fopen(file, "rb");
        assert(mf != NULL);
        char mbuf[512];
        size_t mn = fread(mbuf, 1, sizeof(mbuf) - 1, mf);
        fclose(mf);
        mbuf[mn] = '\0';
        assert(strstr(mbuf, "version=0\n") != NULL);
        assert(strstr(mbuf, "suppress_app_ids=FAKE00000\n") != NULL);
    }

    /* Plan update (force=0): must queue nano-jb (retired variant migration),
     * nano-store (legacy nano-manager migration), and websrv (v0 -> v1),
     * skip ftpsrv (already ps5-nano-store v1). */
    char queue[8][48];
    size_t n = manager_plan_update_all(m, apps_root, 0, queue, 8);
    assert(n == 3);
    assert(strcmp(queue[0], "nano-jb") == 0);
    assert(strcmp(queue[1], "nano-store") == 0);
    assert(strcmp(queue[2], "websrv") == 0);

    /* Once WKKS00001 is written with ps5-nano-jb v8 (nano-jb) and WKMG00001 with ps5-nano-store v1,
     * only websrv remains outdated. */
    assert(manager_write_meta(apps_root, &m->profiles[0], "8") == 0);
    assert(manager_write_meta(apps_root, &m->profiles[1], "1") == 0);
    assert(manager_scan_installed(apps_root, "WKKS00001", &inst) == 0);
    assert(strcmp(inst.profile_id, "nano-jb") == 0);
    assert(strcmp(inst.repo, MANAGER_JB_REPO) == 0);
    assert(manager_profile_needs_update(m, &m->profiles[0], &inst) == 0);
    assert(manager_scan_installed(apps_root, "WKMG00001", &inst) == 0);
    assert(strcmp(inst.profile_id, "nano-store") == 0);
    assert(strcmp(inst.repo, MANAGER_REPO) == 0);
    assert(manager_profile_needs_update(m, &m->profiles[1], &inst) == 0);
    n = manager_plan_update_all(m, apps_root, 0, queue, 8);
    assert(n == 1 && strcmp(queue[0], "websrv") == 0);

    /* Plan update (force=1): must queue all 4 installed apps */
    n = manager_plan_update_all(m, apps_root, 1, queue, 8);
    assert(n == 4);
    assert(strcmp(queue[0], "nano-jb") == 0);
    assert(strcmp(queue[1], "nano-store") == 0);
    assert(strcmp(queue[2], "ftpsrv") == 0);
    assert(strcmp(queue[3], "websrv") == 0);

    /* Validate install selection */
    char err[160] = "";
    char good_sel[2][48] = { "nano-jb", "ftpsrv" };
    assert(manager_validate_install_selection(m, good_sel, 2, err, sizeof(err)) == 0);

    /* Duplicate Title ID conflict check using a temporary 2-variant manifest */
    ManagerManifest variant_m = *m;
    variant_m.profiles[variant_m.profile_count] = variant_m.profiles[0];
    snprintf(variant_m.profiles[variant_m.profile_count].id, 48, "nano-jb-alt");
    snprintf(variant_m.profiles[variant_m.profile_count].variant_of, 48, "nano-jb");
    variant_m.profile_count++;
    char conflict_sel[2][48] = { "nano-jb", "nano-jb-alt" };
    assert(manager_validate_install_selection(&variant_m, conflict_sel, 2, err, sizeof(err)) != 0);

    char dup_sel[2][48] = { "ftpsrv", "ftpsrv" };
    assert(manager_validate_install_selection(m, dup_sel, 2, err, sizeof(err)) != 0);

    char unknown_sel[1][48] = { "nonexistent" };
    assert(manager_validate_install_selection(m, unknown_sel, 1, err, sizeof(err)) != 0);
}

static void test_dns_fallback(void) {
    uint8_t pkt[DNS_FALLBACK_MAX_PACKET];
    size_t qlen = manager_dns_build_query("github.com", 0x1234, pkt, sizeof(pkt));
    assert(qlen == 12 + 12 + 4);
    assert(pkt[0] == 0x12 && pkt[1] == 0x34);
    assert(pkt[12] == 6 && memcmp(&pkt[13], "github", 6) == 0);
    assert(pkt[19] == 3 && memcmp(&pkt[20], "com", 3) == 0);
    assert(pkt[23] == 0);

    /* Reject invalid host or tiny buffer */
    assert(manager_dns_build_query("", 1, pkt, sizeof(pkt)) == 0);
    assert(manager_dns_build_query("github.com", 1, pkt, 10) == 0);

    /* Craft a valid DNS reply with 1 CNAME + 1 A record (140.82.121.4) */
    uint8_t resp[] = {
        0x12, 0x34, /* TXID */
        0x81, 0x80, /* QR=1, RD=1, RA=1, RCODE=0 */
        0x00, 0x01, /* QDCOUNT=1 */
        0x00, 0x02, /* ANCOUNT=2 */
        0x00, 0x00, /* NSCOUNT=0 */
        0x00, 0x00, /* ARCOUNT=0 */
        /* Question: github.com A IN */
        6, 'g','i','t','h','u','b', 3, 'c','o','m', 0,
        0x00, 0x01, 0x00, 0x01,
        /* Answer 1: CNAME -> pointer 0xC00C, type=5, class=1, ttl=60, rdlen=2, target=0xC00C */
        0xC0, 0x0C, 0x00, 0x05, 0x00, 0x01, 0x00, 0x00, 0x00, 0x3C, 0x00, 0x02, 0xC0, 0x0C,
        /* Answer 2: A -> pointer 0xC00C, type=1, class=1, ttl=60, rdlen=4, 140.82.121.4 */
        0xC0, 0x0C, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00, 0x3C, 0x00, 0x04,
        140, 82, 121, 4
    };
    uint32_t ip = 0;
    assert(manager_dns_parse_a_response(resp, sizeof(resp), 0x1234, &ip) == 0);
    struct in_addr a;
    a.s_addr = ip;
    assert(strcmp(inet_ntoa(a), "140.82.121.4") == 0);

    /* Wrong TXID returns -2 (retryable stray packet), NXDOMAIN returns -1 (definitive error) */
    assert(manager_dns_parse_a_response(resp, sizeof(resp), 0x5678, &ip) == -2);

    /* NXDOMAIN (RCODE=3) rejected with -1 */
    resp[3] = 0x83;
    assert(manager_dns_parse_a_response(resp, sizeof(resp), 0x1234, &ip) == -1);
    resp[3] = 0x80;

    /* Truncated answer rejected */
    assert(manager_dns_parse_a_response(resp, sizeof(resp) - 2, 0x1234, &ip) != 0);
}

static void test_decoupled_catalog_and_sha256(const char *tmpdir) {
    const char *cat_json =
        "{"
        "\"schema\":1,"
        "\"version\":\"catalog\","
        "\"tag\":\"catalog\","
        "\"repo\":\"victorgmbraga/ps5-nano-store\","
        "\"generated_at\":\"2026-12-23T12:00:00Z\","
        "\"profiles\":["
          "{"
            "\"id\":\"nano-store\","
            "\"variant_of\":\"\","
            "\"app_name\":\"Nano Store\","
            "\"title_id\":\"WKMG00001\","
            "\"port\":18191,"
            "\"thread_name\":\"wkmn.elf\","
            "\"placement\":\"media\","
            "\"hide_after_launch\":false,"
            "\"summary\":\"Online app store, installer & updater (v3)\","
            "\"version\":\"3\","
            "\"tag\":\"v3\","
            "\"repo\":\"victorgmbraga/ps5-nano-store\","
            "\"elf\":\"nano-store-shortcut_v3.elf\","
            "\"sha256\":\"1111111111111111111111111111111111111111111111111111111111111111\","
            "\"size\":2650000,"
            "\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/v3/nano-store-shortcut_v3.elf\""
          "},"
          "{"
            "\"id\":\"ftpsrv\","
            "\"variant_of\":\"\","
            "\"app_name\":\"FTP Server\","
            "\"title_id\":\"WKFT00001\","
            "\"port\":18186,"
            "\"thread_name\":\"wkft.elf\","
            "\"placement\":\"media\","
            "\"hide_after_launch\":false,"
            "\"summary\":\"ftpsrv v0.23\","
            "\"version\":\"0.23\","
            "\"tag\":\"v0.23\","
            "\"repo\":\"victorgmbraga/ps5-nano-store\","
            "\"elf\":\"nano-store-ftpsrv_v0.23.elf\","
            "\"sha256\":\"2222222222222222222222222222222222222222222222222222222222222222\","
            "\"size\":590000,"
            "\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/catalog/nano-store-ftpsrv_v0.23.elf\""
          "}"
        "]"
        "}";

    ManagerManifest cm;
    char err[160] = "";
    assert(manager_manifest_parse(cat_json, strlen(cat_json), MANAGER_ALLOWED_URL_PREFIX,
                                  &cm, err, sizeof(err)) == 0);
    assert(strcmp(cm.version, "catalog") == 0);
    assert(cm.profile_count == 2);
    assert(strcmp(cm.profiles[0].version, "3") == 0);
    assert(strcmp(cm.profiles[0].tag, "v3") == 0);
    assert(strcmp(cm.profiles[1].version, "0.23") == 0);
    assert(strcmp(cm.profiles[1].tag, "v0.23") == 0);

    char apps_root[256];
    char dir[320];
    char file[384];
    snprintf(apps_root, sizeof(apps_root), "%s/cat_apps", tmpdir);
    assert(mkdir(apps_root, 0755) == 0);
    snprintf(dir, sizeof(dir), "%s/WKFT00001", apps_root);
    assert(mkdir(dir, 0755) == 0);
    snprintf(dir, sizeof(dir), "%s/WKFT00001/sce_sys", apps_root);
    assert(mkdir(dir, 0755) == 0);
    snprintf(file, sizeof(file), "%s/param.json", dir);
    write_file_str(file, "{\"titleId\":\"WKFT00001\",\"titleName\":\"FTP Server\"}");

    /* Write per-app version + sha256 via manager_write_meta */
    assert(manager_write_meta(apps_root, &cm.profiles[1], cm.profiles[1].version) == 0);

    InstalledApp inst;
    assert(manager_scan_installed(apps_root, "WKFT00001", &inst) == 0);
    assert(inst.installed == 1 && inst.legacy == 0);
    assert(strcmp(inst.version, "0.23") == 0);
    assert(strcmp(inst.sha256, "2222222222222222222222222222222222222222222222222222222222222222") == 0);
    assert(manager_profile_needs_update(&cm, &cm.profiles[1], &inst) == 0);

    /* Engine rebuild keeping the same upstream app version (0.23) but changing ELF sha256
     * must be detected as an available update. */
    snprintf(cm.profiles[1].sha256, sizeof(cm.profiles[1].sha256),
             "3333333333333333333333333333333333333333333333333333333333333333");
    assert(manager_profile_needs_update(&cm, &cm.profiles[1], &inst) == 1);

    /* Uppercase sha256 in nano_meta.txt must normalize to lowercase and match */
    snprintf(cm.profiles[1].sha256, sizeof(cm.profiles[1].sha256),
             "abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789");
    snprintf(file, sizeof(file), "%s/nano_meta.txt", dir);
    write_file_str(file, "profile=ftpsrv\nversion=0.23\ntitle_id=WKFT00001\napp_name=FTP Server\nrepo=victorgmbraga/ps5-nano-store\nsha256=ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789ABCDEF0123456789\n");
    assert(manager_scan_installed(apps_root, "WKFT00001", &inst) == 0);
    assert(strcmp(inst.sha256, "abcdef0123456789abcdef0123456789abcdef0123456789abcdef0123456789") == 0);
    assert(manager_profile_needs_update(&cm, &cm.profiles[1], &inst) == 0);

    /* Direct standalone install (no sha256 recorded in nano_meta.txt) with matching version
     * and repo must NOT falsely report an update. */
    snprintf(file, sizeof(file), "%s/nano_meta.txt", dir);
    write_file_str(file, "profile=ftpsrv\nversion=0.23\ntitle_id=WKFT00001\napp_name=FTP Server\nrepo=victorgmbraga/ps5-nano-store\n");
    assert(manager_scan_installed(apps_root, "WKFT00001", &inst) == 0);
    assert(inst.sha256[0] == '\0');
    assert(manager_profile_needs_update(&cm, &cm.profiles[1], &inst) == 0);
}

static void test_homebrew_packages_and_zip_extract(const char *tmpdir) {
    const char *pkg_manifest =
        "{"
        "\"schema\":1,"
        "\"version\":\"catalog\","
        "\"tag\":\"catalog\","
        "\"repo\":\"victorgmbraga/ps5-nano-store\","
        "\"generated_at\":\"2026-12-24T12:00:00Z\","
        "\"profiles\":["
          "{"
            "\"id\":\"ftpsrv\","
            "\"app_name\":\"FTP Server\","
            "\"title_id\":\"WKFT00001\","
            "\"port\":18186,"
            "\"thread_name\":\"wkft.elf\","
            "\"placement\":\"media\","
            "\"hide_after_launch\":false,"
            "\"summary\":\"ftpsrv v0.23\","
            "\"version\":\"0.23\","
            "\"tag\":\"v0.23\","
            "\"repo\":\"victorgmbraga/ps5-nano-store\","
            "\"elf\":\"nano-store-ftpsrv_v0.23.elf\","
            "\"sha256\":\"2222222222222222222222222222222222222222222222222222222222222222\","
            "\"size\":590000,"
            "\"url\":\"https://github.com/victorgmbraga/ps5-nano-store/releases/download/catalog/nano-store-ftpsrv_v0.23.elf\""
          "}"
        "],"
        "\"packages\":["
          "{"
            "\"id\":\"prosperostore\","
            "\"kind\":\"homebrew_zip\","
            "\"app_name\":\"ProsperoStore\","
            "\"author\":\"darkxex\","
            "\"title_id\":\"PPSA99000\","
            "\"placement\":\"games\","
            "\"summary\":\"Native PS5 homebrew app store\","
            "\"version\":\"1.000.124\","
            "\"tag\":\"v1.000.124\","
            "\"repo\":\"darkxex/ProsperoStore\","
            "\"asset\":\"PPSA99000.zip\","
            "\"sha256\":\"d09651af5acd53fd8fb903740112f762fa61be324f62b2d9e7ba067f6d443250\","
            "\"size\":32018948,"
            "\"url\":\"https://github.com/darkxex/ProsperoStore/releases/download/v1.000.124/PPSA99000.zip\","
            "\"install_dir\":\"/data/homebrew/PPSA99000\","
            "\"zip_root\":\"PPSA99000\""
          "}"
        "]"
        "}";

    ManagerManifest m;
    char err[160] = "";
    assert(manager_manifest_parse(pkg_manifest, strlen(pkg_manifest), MANAGER_ALLOWED_URL_PREFIX,
                                  &m, err, sizeof(err)) == 0);
    assert(m.profile_count == 2);
    const ManagerProfile *ps = &m.profiles[1];
    assert(strcmp(ps->id, "prosperostore") == 0);
    assert(ps->kind == MANAGER_KIND_HOMEBREW_ZIP);
    assert(strcmp(ps->title_id, "PPSA99000") == 0);
    assert(strcmp(ps->author, "darkxex") == 0);
    assert(strcmp(ps->repo, "darkxex/ProsperoStore") == 0);
    assert(strcmp(ps->elf, "PPSA99000.zip") == 0);
    assert(strcmp(ps->install_dir, "/data/homebrew/PPSA99000") == 0);
    assert(strcmp(ps->zip_root, "PPSA99000") == 0);

    /* Security rejections for package manifest entries */
    ManagerManifest bad;
    const char *bad_pkg_url =
        "{\"schema\":1,\"version\":\"catalog\",\"tag\":\"catalog\",\"profiles\":[],\"packages\":[{"
        "\"id\":\"prosperostore\",\"kind\":\"homebrew_zip\",\"app_name\":\"ProsperoStore\","
        "\"title_id\":\"PPSA99000\",\"repo\":\"darkxex/ProsperoStore\",\"asset\":\"PPSA99000.zip\","
        "\"sha256\":\"d09651af5acd53fd8fb903740112f762fa61be324f62b2d9e7ba067f6d443250\","
        "\"size\":1024,\"url\":\"https://github.com/evil/ProsperoStore/releases/download/v1/PPSA99000.zip\"}]}";
    assert(manager_manifest_parse(bad_pkg_url, strlen(bad_pkg_url), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    const char *bad_pkg_dir =
        "{\"schema\":1,\"version\":\"catalog\",\"tag\":\"catalog\",\"profiles\":[],\"packages\":[{"
        "\"id\":\"prosperostore\",\"kind\":\"homebrew_zip\",\"app_name\":\"ProsperoStore\","
        "\"title_id\":\"PPSA99000\",\"repo\":\"darkxex/ProsperoStore\",\"asset\":\"PPSA99000.zip\","
        "\"sha256\":\"d09651af5acd53fd8fb903740112f762fa61be324f62b2d9e7ba067f6d443250\","
        "\"size\":1024,\"install_dir\":\"/user/app/PPSA99000\","
        "\"url\":\"https://github.com/darkxex/ProsperoStore/releases/download/v1/PPSA99000.zip\"}]}";
    assert(manager_manifest_parse(bad_pkg_dir, strlen(bad_pkg_dir), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    const char *bad_pkg_npxs =
        "{\"schema\":1,\"version\":\"catalog\",\"tag\":\"catalog\",\"profiles\":[],\"packages\":[{"
        "\"id\":\"evil\",\"kind\":\"homebrew_zip\",\"app_name\":\"Evil\","
        "\"title_id\":\"NPXS40002\",\"repo\":\"darkxex/ProsperoStore\",\"asset\":\"NPXS40002.zip\","
        "\"sha256\":\"d09651af5acd53fd8fb903740112f762fa61be324f62b2d9e7ba067f6d443250\","
        "\"size\":1024,\"url\":\"https://github.com/darkxex/ProsperoStore/releases/download/v1/NPXS40002.zip\"}]}";
    assert(manager_manifest_parse(bad_pkg_npxs, strlen(bad_pkg_npxs), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    /* Package URL with extra slash inside release tag segment rejected */
    const char *bad_pkg_slash =
        "{\"schema\":1,\"version\":\"catalog\",\"tag\":\"catalog\",\"profiles\":[],\"packages\":[{"
        "\"id\":\"prosperostore\",\"kind\":\"homebrew_zip\",\"app_name\":\"ProsperoStore\","
        "\"title_id\":\"PPSA99000\",\"repo\":\"darkxex/ProsperoStore\",\"asset\":\"PPSA99000.zip\","
        "\"sha256\":\"d09651af5acd53fd8fb903740112f762fa61be324f62b2d9e7ba067f6d443250\","
        "\"size\":1024,\"url\":\"https://github.com/darkxex/ProsperoStore/releases/download/v1/sub/PPSA99000.zip\"}]}";
    assert(manager_manifest_parse(bad_pkg_slash, strlen(bad_pkg_slash), MANAGER_ALLOWED_URL_PREFIX,
                                  &bad, err, sizeof(err)) != 0);

    /* End-to-end ZIP extraction, 0777 permissions, installed_scan, upgrade, and rollback */
    char hb_root[256];
    char apps_root[256];
    char zip_path[320];
    snprintf(hb_root, sizeof(hb_root), "%s/homebrew", tmpdir);
    snprintf(apps_root, sizeof(apps_root), "%s/hb_apps", tmpdir);
    assert(mkdir(apps_root, 0755) == 0);

    snprintf(zip_path, sizeof(zip_path), "%s/valid_ppsa99000.zip", tmpdir);
    assert(manager_zip_install_homebrew(zip_path, hb_root, ps, "1.000.124", err, sizeof(err)) == 0);

    char check_file[384];
    struct stat st;
    snprintf(check_file, sizeof(check_file), "%s/PPSA99000/eboot.bin", hb_root);
    assert(stat(check_file, &st) == 0 && S_ISREG(st.st_mode));
    assert((st.st_mode & 0777) == 0777);
    snprintf(check_file, sizeof(check_file), "%s/PPSA99000/assets/audio/index.txt", hb_root);
    assert(stat(check_file, &st) == 0 && S_ISREG(st.st_mode));
    assert((st.st_mode & 0777) == 0777);

    InstalledApp inst;
    assert(manager_scan_profile_installed(apps_root, hb_root, ps, &inst) == 0);
    assert(inst.installed == 1 && inst.legacy == 0);
    assert(inst.kind == MANAGER_KIND_HOMEBREW_ZIP);
    assert(strcmp(inst.profile_id, "prosperostore") == 0);
    assert(strcmp(inst.version, "1.000.124") == 0);
    assert(strcmp(inst.repo, "darkxex/ProsperoStore") == 0);
    assert(manager_profile_needs_update(&m, ps, &inst) == 0);

    /* Version bump must be planned by manager_plan_update_all_ex */
    ManagerManifest m_next = m;
    snprintf(m_next.profiles[1].version, sizeof(m_next.profiles[1].version), "1.000.125");
    char queue[8][48];
    size_t qn = manager_plan_update_all_ex(&m_next, apps_root, hb_root, 0, queue, 8);
    assert(qn == 1 && strcmp(queue[0], "prosperostore") == 0);

    /* Failed upgrade (bad CRC, traversal, symlink, FIFO, LFH mismatch/encrypted, deep nest,
     * missing eboot, stored size mismatch) must fail AND preserve existing PPSA99000 intact! */
    const char *bad_zips[] = {
        "traversal.zip", "symlink.zip", "fifo.zip", "lfh_method_mismatch.zip",
        "lfh_encrypted.zip", "deep_nest.zip", "missing_eboot.zip", "bad_crc.zip",
        "stored_mismatch.zip"
    };
    for (size_t i = 0; i < sizeof(bad_zips) / sizeof(bad_zips[0]); i++) {
        snprintf(zip_path, sizeof(zip_path), "%s/%s", tmpdir, bad_zips[i]);
        assert(manager_zip_install_homebrew(zip_path, hb_root, &m_next.profiles[1],
                                            "1.000.125", err, sizeof(err)) != 0);
    }
    /* Symlinked zip archive path itself must be rejected (O_NOFOLLOW) */
    {
        char real_zip[320], link_zip[320];
        snprintf(real_zip, sizeof(real_zip), "%s/upgrade_ppsa99000.zip", tmpdir);
        snprintf(link_zip, sizeof(link_zip), "%s/link_upgrade.zip", tmpdir);
        assert(symlink(real_zip, link_zip) == 0);
        assert(manager_zip_install_homebrew(link_zip, hb_root, &m_next.profiles[1],
                                            "1.000.125", err, sizeof(err)) != 0);
        (void)unlink(link_zip);
    }
    /* Existing v1.000.124 install must still be completely intact! */
    assert(manager_scan_profile_installed(apps_root, hb_root, ps, &inst) == 0);
    assert(inst.installed == 1 && strcmp(inst.version, "1.000.124") == 0);

    /* Successful atomic upgrade to v1.000.125 */
    snprintf(zip_path, sizeof(zip_path), "%s/upgrade_ppsa99000.zip", tmpdir);
    assert(manager_zip_install_homebrew(zip_path, hb_root, &m_next.profiles[1],
                                        "1.000.125", err, sizeof(err)) == 0);
    assert(manager_scan_profile_installed(apps_root, hb_root, &m_next.profiles[1], &inst) == 0);
    assert(inst.installed == 1 && strcmp(inst.version, "1.000.125") == 0);
    /* Stale audio file from v1.000.124 must no longer exist after atomic directory swap */
    snprintf(check_file, sizeof(check_file), "%s/PPSA99000/assets/audio/index.txt", hb_root);
    assert(stat(check_file, &st) != 0);

    /* Symlinked base path (simulating PS5 /data -> /user/data) MUST succeed! */
    {
        char real_data[256], data_link[256], sym_hb_root[300];
        snprintf(real_data, sizeof(real_data), "%s/user_data", tmpdir);
        snprintf(data_link, sizeof(data_link), "%s/data_symlink", tmpdir);
        assert(mkdir(real_data, 0755) == 0);
        assert(symlink(real_data, data_link) == 0);
        snprintf(sym_hb_root, sizeof(sym_hb_root), "%s/homebrew", data_link);
        snprintf(zip_path, sizeof(zip_path), "%s/valid_ppsa99000.zip", tmpdir);
        assert(manager_zip_install_homebrew(zip_path, sym_hb_root, ps, "1.000.124", err, sizeof(err)) == 0);
        snprintf(check_file, sizeof(check_file), "%s/PPSA99000/eboot.bin", sym_hb_root);
        assert(stat(check_file, &st) == 0 && S_ISREG(st.st_mode));
    }

    /* Newline injection in manager_write_meta must be rejected */
    {
        ManagerProfile bad_prof = m.profiles[0];
        snprintf(bad_prof.app_name, sizeof(bad_prof.app_name), "FTP\nrepo=evil/repo");
        assert(manager_write_meta(apps_root, &bad_prof, "1.0") != 0);
    }

    /* Kind-aware variant matching: shortcut InstalledApp must NOT match homebrew_zip profile */
    {
        InstalledApp wrong_kind;
        memset(&wrong_kind, 0, sizeof(wrong_kind));
        wrong_kind.installed = 1;
        wrong_kind.kind = MANAGER_KIND_SHORTCUT;
        snprintf(wrong_kind.title_id, sizeof(wrong_kind.title_id), "PPSA99000");
        snprintf(wrong_kind.profile_id, sizeof(wrong_kind.profile_id), "prosperostore");
        assert(manager_match_installed_variant(&m, &wrong_kind) == NULL);
    }

    /* Dynamic offline scan must find all managed shortcuts (including newer/future apps)
     * and homebrew packages, while ignoring unrelated retail PS5 games. */
    {
        char d[320], f[384];
        /* Retail game without nano_meta.txt -> must be ignored */
        snprintf(d, sizeof(d), "%s/PPSA01234", apps_root);
        assert(mkdir(d, 0755) == 0);
        snprintf(d, sizeof(d), "%s/PPSA01234/sce_sys", apps_root);
        assert(mkdir(d, 0755) == 0);
        snprintf(f, sizeof(f), "%s/param.json", d);
        write_file_str(f, "{\"titleId\":\"PPSA01234\",\"titleName\":\"Retail Game\"}");

        /* Newer catalog shortcut WKUP00001 + future WKZZ00001 with nano_meta.txt */
        snprintf(d, sizeof(d), "%s/WKUP00001", apps_root);
        assert(mkdir(d, 0755) == 0);
        snprintf(d, sizeof(d), "%s/WKUP00001/sce_sys", apps_root);
        assert(mkdir(d, 0755) == 0);
        snprintf(f, sizeof(f), "%s/param.json", d);
        write_file_str(f, "{\"titleId\":\"WKUP00001\",\"titleName\":\"PS5Upload\"}");
        snprintf(f, sizeof(f), "%s/nano_meta.txt", d);
        write_file_str(f, "profile=ps5upload\nversion=14.0.2\ntitle_id=WKUP00001\napp_name=PS5Upload\n");

        snprintf(d, sizeof(d), "%s/WKZZ00001", apps_root);
        assert(mkdir(d, 0755) == 0);
        snprintf(d, sizeof(d), "%s/WKZZ00001/sce_sys", apps_root);
        assert(mkdir(d, 0755) == 0);
        snprintf(f, sizeof(f), "%s/param.json", d);
        write_file_str(f, "{\"titleId\":\"WKZZ00001\",\"titleName\":\"Future App\"}");
        snprintf(f, sizeof(f), "%s/nano_meta.txt", d);
        write_file_str(f, "profile=future-app\nversion=1.0\ntitle_id=WKZZ00001\napp_name=Future App\n");

        /* Legacy pre-meta WKKS00001 and WKNV00001 must be discovered; 0-byte param.json ignored */
        snprintf(d, sizeof(d), "%s/WKKS00001", apps_root);
        assert(mkdir(d, 0755) == 0);
        snprintf(d, sizeof(d), "%s/WKKS00001/sce_sys", apps_root);
        assert(mkdir(d, 0755) == 0);
        snprintf(f, sizeof(f), "%s/param.json", d);
        write_file_str(f, "{\"titleId\":\"WKKS00001\",\"titleName\":\"Nano JB\"}");

        snprintf(d, sizeof(d), "%s/WKNV00001", apps_root);
        assert(mkdir(d, 0755) == 0);
        snprintf(d, sizeof(d), "%s/WKNV00001/sce_sys", apps_root);
        assert(mkdir(d, 0755) == 0);
        snprintf(f, sizeof(f), "%s/param.json", d);
        write_file_str(f, "{\"titleId\":\"WKNV00001\",\"titleName\":\"NexoVR\"}");

        snprintf(d, sizeof(d), "%s/WKFT00001", apps_root);
        assert(mkdir(d, 0755) == 0);
        snprintf(d, sizeof(d), "%s/WKFT00001/sce_sys", apps_root);
        assert(mkdir(d, 0755) == 0);
        snprintf(f, sizeof(f), "%s/param.json", d);
        write_file_str(f, ""); /* 0-byte corrupt param.json must NOT count as installed */

        /* Symlinked param.json must NOT count as installed */
        char sym_target[384];
        snprintf(sym_target, sizeof(sym_target), "%s/WKKS00001/sce_sys/param.json", apps_root);
        snprintf(d, sizeof(d), "%s/WKEL00001", apps_root);
        assert(mkdir(d, 0755) == 0);
        snprintf(d, sizeof(d), "%s/WKEL00001/sce_sys", apps_root);
        assert(mkdir(d, 0755) == 0);
        snprintf(f, sizeof(f), "%s/param.json", d);
        assert(symlink(sym_target, f) == 0);

        /* ShadowMountPlus mirror of PPSA99000 under /user/app with stale version and
         * kind=homebrew_zip must NOT shadow the authoritative /data/homebrew/PPSA99000 entry. */
        snprintf(d, sizeof(d), "%s/PPSA99000", apps_root);
        assert(mkdir(d, 0755) == 0);
        snprintf(d, sizeof(d), "%s/PPSA99000/sce_sys", apps_root);
        assert(mkdir(d, 0755) == 0);
        snprintf(f, sizeof(f), "%s/param.json", d);
        write_file_str(f, "{\"titleId\":\"PPSA99000\",\"titleName\":\"ProsperoStore\"}");
        snprintf(f, sizeof(f), "%s/nano_meta.txt", d);
        write_file_str(f, "profile=prosperostore\nversion=1.000.100\ntitle_id=PPSA99000\napp_name=ProsperoStore\nkind=homebrew_zip\n");

        InstalledApp local_list[16];
        size_t ln = manager_scan_local_installed(apps_root, hb_root, local_list, 16);
        assert(ln == 5);
        assert(strcmp(local_list[0].title_id, "WKKS00001") == 0 && local_list[0].legacy == 1);
        assert(strcmp(local_list[1].title_id, "WKNV00001") == 0 && local_list[1].legacy == 1);
        assert(strcmp(local_list[2].title_id, "WKUP00001") == 0 && strcmp(local_list[2].profile_id, "ps5upload") == 0);
        assert(strcmp(local_list[3].title_id, "WKZZ00001") == 0 && strcmp(local_list[3].profile_id, "future-app") == 0);
        assert(strcmp(local_list[4].title_id, "PPSA99000") == 0 &&
               local_list[4].kind == MANAGER_KIND_HOMEBREW_ZIP &&
               strcmp(local_list[4].version, "1.000.125") == 0);
    }
}

int main(int argc, char **argv) {
    assert(argc == 2);
    ManagerManifest m;
    test_sha256(argv[1]);
    test_manifest_parse_and_security(&m);
    test_request_parsers();
    test_installed_scan_and_planning(argv[1], &m);
    test_dns_fallback();
    test_decoupled_catalog_and_sha256(argv[1]);
    test_homebrew_packages_and_zip_extract(argv[1]);
    printf("store host unit tests passed.\n");
    return 0;
}

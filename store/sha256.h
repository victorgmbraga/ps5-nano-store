#pragma once

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t data[64];
    uint32_t datalen;
    uint64_t bitlen;
    uint32_t state[8];
} ManagerSha256Ctx;

void manager_sha256_init(ManagerSha256Ctx *ctx);
void manager_sha256_update(ManagerSha256Ctx *ctx, const uint8_t *data, size_t len);
void manager_sha256_final(ManagerSha256Ctx *ctx, uint8_t hash[32]);
void manager_sha256_hex(const uint8_t hash[32], char out_hex[65]);
int manager_sha256_file(const char *path, char out_hex[65]);

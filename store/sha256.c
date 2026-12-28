// SPDX-License-Identifier: GPL-3.0-or-later
/* Self-contained FIPS 180-4 SHA-256 for verifying downloaded release ELFs. */

#include <fcntl.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "sha256.h"

static const uint32_t k_sha256[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

static inline uint32_t rotr32(uint32_t x, unsigned int n) {
    return (x >> n) | (x << (32u - n));
}

static void sha256_transform(ManagerSha256Ctx *ctx, const uint8_t block[64]) {
    uint32_t m[64];
    for (int i = 0; i < 16; i++) {
        m[i] = ((uint32_t)block[i * 4] << 24) |
               ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) |
               ((uint32_t)block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(m[i - 15], 7) ^ rotr32(m[i - 15], 18) ^ (m[i - 15] >> 3);
        uint32_t s1 = rotr32(m[i - 2], 17) ^ rotr32(m[i - 2], 19) ^ (m[i - 2] >> 10);
        m[i] = m[i - 16] + s0 + m[i - 7] + s1;
    }

    uint32_t a = ctx->state[0], b = ctx->state[1], c = ctx->state[2], d = ctx->state[3];
    uint32_t e = ctx->state[4], f = ctx->state[5], g = ctx->state[6], h = ctx->state[7];

    for (int i = 0; i < 64; i++) {
        uint32_t ep1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + ep1 + ch + k_sha256[i] + m[i];
        uint32_t ep0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = ep0 + maj;

        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }

    ctx->state[0] += a; ctx->state[1] += b; ctx->state[2] += c; ctx->state[3] += d;
    ctx->state[4] += e; ctx->state[5] += f; ctx->state[6] += g; ctx->state[7] += h;
}

void manager_sha256_init(ManagerSha256Ctx *ctx) {
    ctx->datalen = 0;
    ctx->bitlen = 0;
    ctx->state[0] = 0x6a09e667u;
    ctx->state[1] = 0xbb67ae85u;
    ctx->state[2] = 0x3c6ef372u;
    ctx->state[3] = 0xa54ff53au;
    ctx->state[4] = 0x510e527fu;
    ctx->state[5] = 0x9b05688cu;
    ctx->state[6] = 0x1f83d9abu;
    ctx->state[7] = 0x5be0cd19u;
}

void manager_sha256_update(ManagerSha256Ctx *ctx, const uint8_t *data, size_t len) {
    if (len == 0) return;

    if (ctx->datalen > 0) {
        size_t need = 64u - ctx->datalen;
        if (len < need) {
            memcpy(ctx->data + ctx->datalen, data, len);
            ctx->datalen += (uint32_t)len;
            return;
        }
        memcpy(ctx->data + ctx->datalen, data, need);
        sha256_transform(ctx, ctx->data);
        ctx->bitlen += 512u;
        ctx->datalen = 0;
        data += need;
        len -= need;
    }

    while (len >= 64u) {
        sha256_transform(ctx, data);
        ctx->bitlen += 512u;
        data += 64u;
        len -= 64u;
    }

    if (len > 0) {
        memcpy(ctx->data, data, len);
        ctx->datalen = (uint32_t)len;
    }
}

void manager_sha256_final(ManagerSha256Ctx *ctx, uint8_t hash[32]) {
    uint32_t i = ctx->datalen;
    if (ctx->datalen < 56u) {
        ctx->data[i++] = 0x80u;
        while (i < 56u) ctx->data[i++] = 0x00u;
    } else {
        ctx->data[i++] = 0x80u;
        while (i < 64u) ctx->data[i++] = 0x00u;
        sha256_transform(ctx, ctx->data);
        memset(ctx->data, 0, 56u);
    }

    ctx->bitlen += (uint64_t)ctx->datalen * 8u;
    for (int j = 0; j < 8; j++) {
        ctx->data[63 - j] = (uint8_t)(ctx->bitlen >> (j * 8));
    }
    sha256_transform(ctx, ctx->data);

    for (int j = 0; j < 8; j++) {
        hash[j * 4]     = (uint8_t)(ctx->state[j] >> 24);
        hash[j * 4 + 1] = (uint8_t)(ctx->state[j] >> 16);
        hash[j * 4 + 2] = (uint8_t)(ctx->state[j] >> 8);
        hash[j * 4 + 3] = (uint8_t)(ctx->state[j]);
    }
}

void manager_sha256_hex(const uint8_t hash[32], char out_hex[65]) {
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        out_hex[i * 2]     = hex[(hash[i] >> 4) & 0x0fu];
        out_hex[i * 2 + 1] = hex[hash[i] & 0x0fu];
    }
    out_hex[64] = '\0';
}

int manager_sha256_file(const char *path, char out_hex[65]) {
    if (!path || !out_hex) {
        return -1;
    }
    int open_flags = O_RDONLY;
#ifdef O_NOFOLLOW
    open_flags |= O_NOFOLLOW;
#endif
#ifdef O_CLOEXEC
    open_flags |= O_CLOEXEC;
#endif
    int fd = open(path, open_flags);
    if (fd < 0) {
        out_hex[0] = '\0';
        return -1;
    }
    struct stat st;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        close(fd);
        out_hex[0] = '\0';
        return -1;
    }
    FILE *f = fdopen(fd, "rb");
    if (!f) {
        close(fd);
        out_hex[0] = '\0';
        return -1;
    }

    ManagerSha256Ctx ctx;
    manager_sha256_init(&ctx);
    uint8_t stack_buf[4096];
    uint8_t *heap_buf = (uint8_t *)malloc(65536u);
    uint8_t *buf = heap_buf ? heap_buf : stack_buf;
    size_t buf_cap = heap_buf ? 65536u : sizeof(stack_buf);
    size_t n;
    while ((n = fread(buf, 1, buf_cap, f)) > 0) {
        manager_sha256_update(&ctx, buf, n);
    }
    free(heap_buf);
    int failed = ferror(f);
    if (fclose(f) != 0) failed = 1;
    if (failed) {
        out_hex[0] = '\0';
        return -1;
    }

    uint8_t hash[32];
    manager_sha256_final(&ctx, hash);
    manager_sha256_hex(hash, out_hex);
    return 0;
}

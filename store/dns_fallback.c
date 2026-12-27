// SPDX-License-Identifier: GPL-3.0-or-later
/* Minimal RFC 1035 UDP DNS A-record query/response helpers (host-testable).
 * Pattern referenced from itsPLK/ps5-payload-manager (GPL-3.0). */

#include <string.h>

#include "dns_fallback.h"

#define DNS_HEADER_SIZE 12u
#define DNS_TYPE_A      1u
#define DNS_CLASS_IN    1u

static uint16_t read_u16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

size_t manager_dns_build_query(const char *host, uint16_t id,
                               uint8_t *buf, size_t cap) {
    if (!host || !buf) return 0;
    size_t host_len = strlen(host);
    if (host_len > 0 && host[host_len - 1] == '.') host_len--;
    if (host_len == 0 || host_len > 253u) return 0;

    size_t need = DNS_HEADER_SIZE + host_len + 2u + 4u;
    if (need > cap) return 0;

    memset(buf, 0, DNS_HEADER_SIZE);
    buf[0] = (uint8_t)(id >> 8);
    buf[1] = (uint8_t)id;
    buf[2] = 0x01u; /* RD */
    buf[5] = 1u;    /* QDCOUNT = 1 */

    size_t pos = DNS_HEADER_SIZE;
    size_t start = 0;
    while (start < host_len) {
        size_t end = start;
        while (end < host_len && host[end] != '.') end++;
        size_t label = end - start;
        if (label == 0 || label > 63u) return 0;
        buf[pos++] = (uint8_t)label;
        memcpy(buf + pos, host + start, label);
        pos += label;
        start = end + 1;
    }
    if (host[host_len - 1] == '.') return 0;
    buf[pos++] = 0u;
    buf[pos++] = 0u;
    buf[pos++] = DNS_TYPE_A;
    buf[pos++] = 0u;
    buf[pos++] = DNS_CLASS_IN;
    return pos;
}

static size_t skip_dns_name(const uint8_t *buf, size_t len, size_t pos) {
    for (int labels = 0; labels < 128; labels++) {
        if (pos >= len) return 0;
        uint8_t c = buf[pos];
        if (c == 0u) return pos + 1u;
        if ((c & 0xC0u) == 0xC0u) return (pos + 2u <= len) ? (pos + 2u) : 0;
        if ((c & 0xC0u) != 0u) return 0;
        pos += 1u + c;
    }
    return 0;
}

/* Parse a DNS response for an A record.
 * Returns 0 on match, -2 on TXID mismatch (caller may keep reading),
 * or -1 on error / NXDOMAIN / SERVFAIL / no A record for this TXID. */
int manager_dns_parse_a_response(const uint8_t *buf, size_t len,
                                 uint16_t id, uint32_t *addr_out) {
    if (!buf || !addr_out || len < DNS_HEADER_SIZE) return -2;
    if (read_u16(buf) != id) return -2;
    if ((buf[2] & 0x80u) == 0u) return -2; /* QR must be response */
    if ((buf[2] & 0x02u) != 0u) return -1; /* TC truncated */
    if ((buf[3] & 0x0Fu) != 0u) return -1; /* RCODE must be NOERROR */

    uint16_t qdcount = read_u16(buf + 4);
    uint16_t ancount = read_u16(buf + 6);
    if (ancount == 0u) return -1;

    size_t pos = DNS_HEADER_SIZE;
    for (uint16_t i = 0; i < qdcount; i++) {
        pos = skip_dns_name(buf, len, pos);
        if (pos == 0 || pos + 4u > len) return -1;
        pos += 4u;
    }

    for (uint16_t i = 0; i < ancount; i++) {
        pos = skip_dns_name(buf, len, pos);
        if (pos == 0 || pos + 10u > len) return -1;
        uint16_t rtype = read_u16(buf + pos);
        uint16_t rclass = read_u16(buf + pos + 2);
        uint16_t rdlen = read_u16(buf + pos + 8);
        pos += 10u;
        if (pos + rdlen > len) return -1;
        if (rtype == DNS_TYPE_A && rclass == DNS_CLASS_IN && rdlen == 4u) {
            memcpy(addr_out, buf + pos, 4u);
            return 0;
        }
        pos += rdlen;
    }
    return -1;
}

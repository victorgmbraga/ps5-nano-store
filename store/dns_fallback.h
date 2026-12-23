#pragma once

#include <stddef.h>
#include <stdint.h>

#define DNS_FALLBACK_MAX_PACKET 512u

/* Build a standard UDP DNS A-record query packet. Returns packet length or 0 on error. */
size_t manager_dns_build_query(const char *host, uint16_t id,
                               uint8_t *buf, size_t cap);

/* Parse an A-record IPv4 address (network byte order) from a DNS UDP reply.
 * Returns 0 on success, -1 if no usable A record was found. */
int manager_dns_parse_a_response(const uint8_t *buf, size_t len,
                                 uint16_t id, uint32_t *addr_out);

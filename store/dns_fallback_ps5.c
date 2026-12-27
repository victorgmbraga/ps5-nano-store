// SPDX-License-Identifier: GPL-3.0-or-later
/* PS5 getaddrinfo() fallback when system DNS lookup returns EAI_FAIL.
 * Queries the PS5's configured primary/secondary DNS directly over UDP/53.
 * Pattern referenced from itsPLK/ps5-payload-manager (GPL-3.0). */

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "dns_fallback.h"
#include "installer_support.h"

extern int sceNetInit(void);
extern int sceNetGetDnsInfo(void *info, int flags);
extern int sceNetCtlGetInfo(int code, void *info);

#define NET_CTL_INFO_PRIMARY_DNS   17
#define NET_CTL_INFO_SECONDARY_DNS 18
#define NET_CTL_INFO_BUFFER_SIZE   256
#define DNS_FALLBACK_TIMEOUT_SEC   2

int __real_getaddrinfo(const char *, const char *,
                       const struct addrinfo *, struct addrinfo **);

static void add_unique_server(struct in_addr *list, size_t *count, size_t cap,
                              struct in_addr candidate) {
    if (candidate.s_addr == INADDR_ANY || *count >= cap) return;
    for (size_t i = 0; i < *count; i++) {
        if (list[i].s_addr == candidate.s_addr) return;
    }
    list[(*count)++] = candidate;
}

static size_t collect_dns_servers(struct in_addr *servers, size_t cap) {
    size_t count = 0;

    /* Prefer live kernel DNS (reflects runtime changes such as nanoDNS 127.0.0.1
     * applied without rebooting SceNetCtl). */
    (void)sceNetInit();
    uint32_t kdns[16];
    memset(kdns, 0, sizeof(kdns));
    int krc = sceNetGetDnsInfo(kdns, 0);
    if (krc >= 1) {
        int n = krc > 2 ? 2 : krc;
        for (int i = 0; i < n; i++) {
            struct in_addr a;
            a.s_addr = kdns[i];
            add_unique_server(servers, &count, cap, a);
        }
    }

    /* Fall back to SceNetCtl cached DNS servers if needed. */
    static const int codes[] = { NET_CTL_INFO_PRIMARY_DNS, NET_CTL_INFO_SECONDARY_DNS };
    for (size_t i = 0; i < sizeof(codes) / sizeof(codes[0]); i++) {
        char info[NET_CTL_INFO_BUFFER_SIZE];
        memset(info, 0, sizeof(info));
        if (sceNetCtlGetInfo(codes[i], info) != 0) continue;
        info[sizeof(info) - 1] = '\0';
        struct in_addr a;
        if (inet_pton(AF_INET, info, &a) == 1) {
            add_unique_server(servers, &count, cap, a);
        }
    }
    return count;
}

static int query_server(const char *host, struct in_addr server, uint32_t *addr_out) {
    static _Atomic unsigned int counter = 0;
    unsigned int seq = atomic_fetch_add_explicit(&counter, 1u, memory_order_relaxed) + 1u;
    uint16_t id = (uint16_t)(((unsigned int)time(NULL) * 2654435761u) ^
                             (unsigned int)(uintptr_t)&id ^ seq);
    uint8_t packet[DNS_FALLBACK_MAX_PACKET];
    size_t len = manager_dns_build_query(host, id, packet, sizeof(packet));
    if (len == 0) return -1;

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return -1;
    (void)fcntl(fd, F_SETFD, FD_CLOEXEC);

    struct timeval timeout = { DNS_FALLBACK_TIMEOUT_SEC, 0 };
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(53);
    addr.sin_addr = server;
#if defined(__FreeBSD__) || defined(__DragonFly__) || \
    defined(__APPLE__) || defined(__PROSPERO__)
    addr.sin_len = sizeof(addr);
#endif

    int rc = -1;
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) == 0 &&
        connect(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0 &&
        send(fd, packet, len, 0) == (ssize_t)len) {
        int eintr_count = 0;
        for (int tries = 0; tries < 4; ) {
            ssize_t got = recv(fd, packet, sizeof(packet), 0);
            if (got < 0 && errno == EINTR) {
                if (++eintr_count >= 8) break;
                continue;
            }
            if (got <= 0) break;
            rc = manager_dns_parse_a_response(packet, (size_t)got, id, addr_out);
            if (rc == 0 || rc == -1) {
                /* Either resolved an A record (0) or received a definitive
                 * error / NXDOMAIN / no-A reply for our TXID (-1); stop now
                 * instead of waiting another 2s timeout on this server. */
                break;
            }
            tries++;
        }
    }
    close(fd);
    return (rc == 0) ? 0 : -1;
}

static int direct_lookup(const char *host, char *ip, size_t ip_size) {
    struct in_addr servers[4];
    size_t count = collect_dns_servers(servers, sizeof(servers) / sizeof(servers[0]));
    for (size_t i = 0; i < count; i++) {
        uint32_t found = 0;
        if (query_server(host, servers[i], &found) != 0) continue;
        if (!inet_ntop(AF_INET, &found, ip, (socklen_t)ip_size)) return -1;
        return 0;
    }
    return -1;
}

int __wrap_getaddrinfo(const char *node, const char *service,
                       const struct addrinfo *hints, struct addrinfo **res) {
    int rc = __real_getaddrinfo(node, service, hints, res);
    if (rc == 0 || !node || (hints && (hints->ai_flags & AI_NUMERICHOST))) {
        return rc;
    }
    if (hints && hints->ai_family != AF_UNSPEC && hints->ai_family != AF_INET) {
        return rc;
    }
    struct in_addr numeric;
    if (inet_pton(AF_INET, node, &numeric) == 1 || strchr(node, ':') != NULL) return rc;

    char ip[INET_ADDRSTRLEN];
    if (direct_lookup(node, ip, sizeof(ip)) != 0) return rc;

    struct addrinfo numeric_hints;
    memset(&numeric_hints, 0, sizeof(numeric_hints));
    if (hints) {
        numeric_hints.ai_flags = hints->ai_flags;
        numeric_hints.ai_socktype = hints->ai_socktype;
        numeric_hints.ai_protocol = hints->ai_protocol;
    }
    numeric_hints.ai_family = AF_INET;
    numeric_hints.ai_flags |= AI_NUMERICHOST;
    return __real_getaddrinfo(ip, service, &numeric_hints, res);
}

// enikk-tap — lightweight loopback TCP/HTTP capture helper for Enikk.
// Captures plaintext local ML traffic on interface "lo" via AF_PACKET when
// granted CAP_NET_RAW (sudo setcap cap_net_raw=ep /path/to/enikk-tap) and
// streams base64-encoded request/response chunks as JSON lines on stdout.

#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <linux/filter.h>
#include <linux/if_ether.h>
#include <linux/if_packet.h>
#include <net/if.h>
#include <netinet/ip.h>
#include <netinet/ip6.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define MAX_FLOWS 256
#define MAX_IGNORE_PORTS 32
#define RECV_BUF_SIZE 65792
#define MAX_CHUNK_EMIT 16384

static volatile sig_atomic_t g_running = 1;
static uint16_t g_ignore_ports[MAX_IGNORE_PORTS];
static int g_ignore_count = 0;

typedef struct {
    bool active;
    bool is_v6;
    uint16_t client_port;
    uint16_t server_port;
    uint32_t next_c2s_seq;
    uint32_t next_s2c_seq;
    bool has_c2s_seq;
    bool has_s2c_seq;
    uint64_t flow_id;
    uint64_t last_seen_ms;
    bool saw_http;
} Flow;

static Flow g_flows[MAX_FLOWS];
static uint64_t g_next_flow_id = 1;

static void on_signal(int sig) {
    (void)sig;
    g_running = 0;
}

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000ULL);
}

static bool is_ignored_port(uint16_t port) {
    for (int i = 0; i < g_ignore_count; ++i) {
        if (g_ignore_ports[i] == port)
            return true;
    }
    return false;
}

static bool starts_with_http_method(const uint8_t *p, size_t len) {
    if (len < 4)
        return false;
    return (len >= 4 && memcmp(p, "GET ", 4) == 0)
        || (len >= 5 && memcmp(p, "POST ", 5) == 0)
        || (len >= 4 && memcmp(p, "PUT ", 4) == 0)
        || (len >= 6 && memcmp(p, "PATCH ", 6) == 0)
        || (len >= 7 && memcmp(p, "DELETE ", 7) == 0)
        || (len >= 5 && memcmp(p, "HEAD ", 5) == 0)
        || (len >= 8 && memcmp(p, "OPTIONS ", 8) == 0);
}

static void emit_b64_event(const char *type, uint64_t flow_id, uint16_t sport, uint16_t dport,
                           const uint8_t *data, size_t len) {
    static const char tbl[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    printf("{\"type\":\"%s\",\"flow\":%llu,\"sport\":%u,\"dport\":%u,\"data\":\"",
           type, (unsigned long long)flow_id, (unsigned)sport, (unsigned)dport);
    size_t i = 0;
    while (i + 2 < len) {
        uint32_t v = ((uint32_t)data[i] << 16) | ((uint32_t)data[i + 1] << 8) | data[i + 2];
        putchar(tbl[(v >> 18) & 63]);
        putchar(tbl[(v >> 12) & 63]);
        putchar(tbl[(v >> 6) & 63]);
        putchar(tbl[v & 63]);
        i += 3;
    }
    if (i < len) {
        uint32_t v = (uint32_t)data[i] << 16;
        if (i + 1 < len)
            v |= (uint32_t)data[i + 1] << 8;
        putchar(tbl[(v >> 18) & 63]);
        putchar(tbl[(v >> 12) & 63]);
        putchar(i + 1 < len ? tbl[(v >> 6) & 63] : '=');
        putchar('=');
    }
    printf("\"}\n");
    fflush(stdout);
}

static void emit_end_event(uint64_t flow_id, uint16_t sport, uint16_t dport) {
    printf("{\"type\":\"end\",\"flow\":%llu,\"sport\":%u,\"dport\":%u}\n",
           (unsigned long long)flow_id, (unsigned)sport, (unsigned)dport);
    fflush(stdout);
}

static Flow *find_or_create_flow(uint16_t sport, uint16_t dport, bool is_v6, bool *is_c2s,
                                 const uint8_t *payload, size_t plen, bool is_syn) {
    uint64_t now = now_ms();
    int free_idx = -1;
    int oldest_idx = 0;
    uint64_t oldest_ts = UINT64_MAX;

    for (int i = 0; i < MAX_FLOWS; ++i) {
        Flow *f = &g_flows[i];
        if (!f->active) {
            if (free_idx < 0)
                free_idx = i;
            continue;
        }
        if (now - f->last_seen_ms > 120000ULL) {
            if (f->saw_http)
                emit_end_event(f->flow_id, f->client_port, f->server_port);
            f->active = false;
            if (free_idx < 0)
                free_idx = i;
            continue;
        }
        if (f->is_v6 == is_v6) {
            if (f->client_port == sport && f->server_port == dport) {
                *is_c2s = true;
                f->last_seen_ms = now;
                return f;
            }
            if (f->client_port == dport && f->server_port == sport) {
                *is_c2s = false;
                f->last_seen_ms = now;
                return f;
            }
        }
        if (f->last_seen_ms < oldest_ts) {
            oldest_ts = f->last_seen_ms;
            oldest_idx = i;
        }
    }

    // Only open a new tracked flow on SYN or an HTTP request line so we know direction.
    bool http_start = starts_with_http_method(payload, plen);
    if (!is_syn && !http_start)
        return NULL;

    int slot = free_idx >= 0 ? free_idx : oldest_idx;
    Flow *f = &g_flows[slot];
    if (f->active && f->saw_http)
        emit_end_event(f->flow_id, f->client_port, f->server_port);
    memset(f, 0, sizeof(*f));
    f->active = true;
    f->is_v6 = is_v6;
    f->client_port = sport;
    f->server_port = dport;
    f->flow_id = g_next_flow_id++;
    f->last_seen_ms = now;
    f->saw_http = http_start;
    *is_c2s = true;
    return f;
}

static bool seq_is_retransmit(uint32_t seq, uint32_t expected) {
    int32_t diff = (int32_t)(seq - expected);
    return diff < 0;
}

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--ignore-port") == 0 && i + 1 < argc && g_ignore_count < MAX_IGNORE_PORTS) {
            int p = atoi(argv[++i]);
            if (p > 0 && p <= 65535)
                g_ignore_ports[g_ignore_count++] = (uint16_t)p;
        }
    }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    int sock = socket(AF_PACKET, SOCK_RAW, htons(ETH_P_ALL));
    if (sock < 0) {
        int err = errno;
        printf("{\"type\":\"status\",\"ok\":false,\"errno\":%d,\"message\":\"%s\"}\n",
               err, strerror(err));
        fflush(stdout);
        return (err == EPERM || err == EACCES) ? 13 : 1;
    }

    unsigned int lo_idx = if_nametoindex("lo");
    if (lo_idx == 0) {
        printf("{\"type\":\"status\",\"ok\":false,\"errno\":%d,\"message\":\"loopback interface lo not found\"}\n", errno);
        fflush(stdout);
        close(sock);
        return 1;
    }

    struct sockaddr_ll sll;
    memset(&sll, 0, sizeof(sll));
    sll.sll_family = AF_PACKET;
    sll.sll_protocol = htons(ETH_P_ALL);
    sll.sll_ifindex = (int)lo_idx;
    if (bind(sock, (struct sockaddr *)&sll, sizeof(sll)) < 0) {
        int err = errno;
        printf("{\"type\":\"status\",\"ok\":false,\"errno\":%d,\"message\":\"bind(lo) failed: %s\"}\n",
               err, strerror(err));
        fflush(stdout);
        close(sock);
        return 1;
    }

    // Kernel BPF filter: accept only IPv4 TCP (proto 6) or IPv6 TCP (next hdr 6).
    struct sock_filter bpf_code[] = {
        BPF_STMT(BPF_LD | BPF_H | BPF_ABS, 12),                  // ethertype
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, ETH_P_IP, 0, 3),     // IPv4?
        BPF_STMT(BPF_LD | BPF_B | BPF_ABS, 23),                  // ip.proto
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, IPPROTO_TCP, 4, 5),  // TCP -> accept
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, ETH_P_IPV6, 0, 4),   // IPv6?
        BPF_STMT(BPF_LD | BPF_B | BPF_ABS, 20),                  // ip6.nxt
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, IPPROTO_TCP, 1, 2),  // TCP -> accept
        BPF_STMT(BPF_RET | BPF_K, 0x00040000),                   // accept up to 256 KiB
        BPF_STMT(BPF_RET | BPF_K, 0),                            // drop
    };
    struct sock_fprog bpf_prog = {
        .len = (unsigned short)(sizeof(bpf_code) / sizeof(bpf_code[0])),
        .filter = bpf_code,
    };
    setsockopt(sock, SOL_SOCKET, SO_ATTACH_FILTER, &bpf_prog, sizeof(bpf_prog));

    printf("{\"type\":\"status\",\"ok\":true,\"message\":\"Loopback HTTP capture active on lo\"}\n");
    fflush(stdout);

    uint8_t *buf = malloc(RECV_BUF_SIZE);
    if (!buf) {
        close(sock);
        return 1;
    }

    while (g_running) {
        struct sockaddr_ll from;
        socklen_t from_len = sizeof(from);
        ssize_t n = recvfrom(sock, buf, RECV_BUF_SIZE, 0, (struct sockaddr *)&from, &from_len);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            break;
        }
        // Loopback delivers both PACKET_OUTGOING and PACKET_HOST for every packet;
        // keep only PACKET_OUTGOING so payloads are never duplicated.
        if (from.sll_pkttype != PACKET_OUTGOING)
            continue;
        if (n < 14 + 20)
            continue;

        uint16_t eth_type = (uint16_t)((buf[12] << 8) | buf[13]);
        size_t l3_off = 14;
        size_t l4_off = 0;
        size_t l3_end = (size_t)n;
        bool is_v6 = false;

        if (eth_type == ETH_P_IP) {
            if ((size_t)n < l3_off + sizeof(struct iphdr))
                continue;
            const struct iphdr *ip = (const struct iphdr *)(buf + l3_off);
            if (ip->protocol != IPPROTO_TCP)
                continue;
            size_t ihl = (size_t)ip->ihl * 4;
            size_t tot = ntohs(ip->tot_len);
            if (ihl < 20 || l3_off + ihl > (size_t)n)
                continue;
            l4_off = l3_off + ihl;
            if (tot >= ihl && l3_off + tot <= (size_t)n)
                l3_end = l3_off + tot;
        } else if (eth_type == ETH_P_IPV6) {
            if ((size_t)n < l3_off + sizeof(struct ip6_hdr))
                continue;
            const struct ip6_hdr *ip6 = (const struct ip6_hdr *)(buf + l3_off);
            if (ip6->ip6_nxt != IPPROTO_TCP)
                continue;
            is_v6 = true;
            l4_off = l3_off + sizeof(struct ip6_hdr);
            size_t plen = ntohs(ip6->ip6_plen);
            if (l4_off + plen <= (size_t)n)
                l3_end = l4_off + plen;
        } else {
            continue;
        }

        if (l4_off + sizeof(struct tcphdr) > l3_end)
            continue;
        const struct tcphdr *tcp = (const struct tcphdr *)(buf + l4_off);
        size_t tcp_hdr_len = (size_t)tcp->doff * 4;
        if (tcp_hdr_len < 20 || l4_off + tcp_hdr_len > l3_end)
            continue;

        uint16_t sport = ntohs(tcp->source);
        uint16_t dport = ntohs(tcp->dest);
        if (is_ignored_port(sport) || is_ignored_port(dport))
            continue;

        const uint8_t *payload = buf + l4_off + tcp_hdr_len;
        size_t plen = l3_end - (l4_off + tcp_hdr_len);
        uint32_t seq = ntohl(tcp->seq);
        bool is_syn = tcp->syn && !tcp->ack;
        bool is_fin = tcp->fin || tcp->rst;

        bool is_c2s = true;
        Flow *f = find_or_create_flow(sport, dport, is_v6, &is_c2s, payload, plen, is_syn);
        if (!f)
            continue;

        if (plen > 0) {
            if (is_c2s) {
                if (f->has_c2s_seq && seq_is_retransmit(seq, f->next_c2s_seq))
                    continue;
                f->has_c2s_seq = true;
                f->next_c2s_seq = seq + (uint32_t)plen;

                // Keep-alive next request on the same TCP connection starts a fresh flow_id.
                if (f->saw_http && f->has_s2c_seq && starts_with_http_method(payload, plen)) {
                    emit_end_event(f->flow_id, f->client_port, f->server_port);
                    f->flow_id = g_next_flow_id++;
                    f->has_s2c_seq = false;
                }
                if (starts_with_http_method(payload, plen))
                    f->saw_http = true;
                if (f->saw_http) {
                    size_t off = 0;
                    while (off < plen) {
                        size_t take = plen - off > MAX_CHUNK_EMIT ? MAX_CHUNK_EMIT : (plen - off);
                        emit_b64_event("req", f->flow_id, f->client_port, f->server_port, payload + off, take);
                        off += take;
                    }
                }
            } else {
                if (f->has_s2c_seq && seq_is_retransmit(seq, f->next_s2c_seq))
                    continue;
                f->has_s2c_seq = true;
                f->next_s2c_seq = seq + (uint32_t)plen;
                if (f->saw_http) {
                    size_t off = 0;
                    while (off < plen) {
                        size_t take = plen - off > MAX_CHUNK_EMIT ? MAX_CHUNK_EMIT : (plen - off);
                        emit_b64_event("res", f->flow_id, f->client_port, f->server_port, payload + off, take);
                        off += take;
                    }
                }
            }
        }

        if (is_fin) {
            if (f->saw_http)
                emit_end_event(f->flow_id, f->client_port, f->server_port);
            f->active = false;
        }
    }

    free(buf);
    close(sock);
    return 0;
}

/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 diskOS contributors */
/* How the Disc and Music Assistant find each other (Sendspin spec, connection.md). Three ways, one at a time:
 *   1. ask:      an mDNS query for _sendspin-server._tcp, then the Disc connects (client-initiated);
 *   2. announce: the Disc is _sendspin._tcp on port 8928 and Music Assistant connects (server-initiated). This also works
 *                where the answers to a query get lost;
 *   3. search:   try the Sendspin port on every address of the Disc's own /24, for networks that drop multicast.
 * Plus names ending in .local, which the C library does not resolve. IPv4 only. Included by sendspin.c, after its utils. */
#include <net/if.h>
#include <sys/ioctl.h>
#include "ss_sha1.h"

#define SS_SERVER_PORT 8927
#define SS_CLIENT_PORT 8928
#define MDNS_PORT 5353
#define SRV_TYPE "_sendspin-server._tcp.local"
#define CLI_TYPE "_sendspin._tcp.local"
enum { RR_A = 1, RR_PTR = 12, RR_TXT = 16, RR_SRV = 33, RR_ANY = 255 };

typedef struct {
    char host[64], path[64];
    int port;
} found_t;

/* the Wi-Fi's address and netmask (network order), 0 without one. $SS_IF: another interface, for tests */
static uint32_t net_ip(uint32_t *mask) {
    const char *ifn = getenv("SS_IF");
    struct ifreq r;
    memset(&r, 0, sizeof r);
    snprintf(r.ifr_name, sizeof r.ifr_name, "%s", ifn && ifn[0] ? ifn : "wlan0");
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0) return 0;
    uint32_t ip = 0;
    if (ioctl(fd, SIOCGIFADDR, &r) == 0) ip = ((struct sockaddr_in *)&r.ifr_addr)->sin_addr.s_addr;
    if (mask) {
        *mask = htonl(0xFFFFFF00);
        if (ip && ioctl(fd, SIOCGIFNETMASK, &r) == 0) *mask = ((struct sockaddr_in *)&r.ifr_addr)->sin_addr.s_addr;
    }
    close(fd);
    return ip;
}
static int ip_usable(uint32_t a) {                          /* an address another device can have */
    uint32_t h = ntohl(a);
    return h && h >> 24 != 127 && h >> 24 != 0 && h >> 28 < 14;
}
static void ip_str(uint32_t a, char *out, size_t n) {
    struct in_addr ia;
    ia.s_addr = a;
    snprintf(out, n, "%s", inet_ntoa(ia));
}

/* ---------------------------------------------------------------- DNS messages */
typedef struct {
    uint8_t b[1400];
    int n;
} pkt_t;
static void pk(pkt_t *p, const void *d, int n) {
    if (n < 0 || p->n + n > (int)sizeof p->b) return;
    memcpy(p->b + p->n, d, (size_t)n);
    p->n += n;
}
static void pk16(pkt_t *p, unsigned v) {
    uint8_t b[2] = { (uint8_t)(v >> 8), (uint8_t)v };
    pk(p, b, 2);
}
static void pk_label(pkt_t *p, const char *s, int l) {
    if (l < 1 || l > 63) return;
    uint8_t c = (uint8_t)l;
    pk(p, &c, 1);
    pk(p, s, l);
}
/* a name; what comes before "._sendspin" is one label, even with dots in it */
static void pk_name(pkt_t *p, const char *s) {
    const char *t = strstr(s, "._sendspin");
    if (t) {
        pk_label(p, s, (int)(t - s));
        s = t + 1;
    }
    while (*s) {
        int l = (int)strcspn(s, ".");
        pk_label(p, s, l);
        s += l;
        if (*s) s++;
    }
    pk(p, "", 1);
}
static void pk_head(pkt_t *p, unsigned id, unsigned flags, int qd, int an, int ar) {
    p->n = 0;
    pk16(p, id);
    pk16(p, flags);
    pk16(p, (unsigned)qd);
    pk16(p, (unsigned)an);
    pk16(p, 0);
    pk16(p, (unsigned)ar);
}
static int dns_name(const uint8_t *m, int n, int o, char *out, int on) {   /* returns offset after the name, -1 bad */
    int end = -1, len = 0, hops = 0, closed = 0;
    while (o < n) {
        int l = m[o];
        if (l == 0) {
            o++;
            closed = 1;
            break;
        }
        if ((l & 0xC0) == 0xC0) {
            if (o + 1 >= n || ++hops > 16) return -1;
            if (end < 0) end = o + 2;
            o = ((l & 0x3F) << 8) | m[o + 1];
            continue;
        }
        if (l > 63 || o + 1 + l > n) return -1;
        if (len && len < on - 1) out[len++] = '.';
        for (int i = 0; i < l && len < on - 1; i++) out[len++] = (char)m[o + 1 + i];
        o += 1 + l;
    }
    out[len] = 0;
    if (!closed) return -1;
    return end >= 0 ? end : o;
}
typedef struct {
    char nm[256];
    int type, rd, rl;                                      /* where its data is */
    uint32_t ttl;
} rr_t;
static int rr_next(const uint8_t *m, int n, int *o, rr_t *r) {              /* 1 a record, 0 no more (or bad) */
    int p = dns_name(m, n, *o, r->nm, sizeof r->nm);
    if (p < 0 || p + 10 > n) return 0;
    r->type = m[p] << 8 | m[p + 1];
    r->ttl = (uint32_t)m[p + 4] << 24 | (uint32_t)m[p + 5] << 16 | (uint32_t)m[p + 6] << 8 | m[p + 7];
    r->rl = m[p + 8] << 8 | m[p + 9];
    r->rd = p + 10;
    if (r->rd + r->rl > n) return 0;
    *o = r->rd + r->rl;
    return 1;
}

/* ---------------------------------------------------------------- mDNS: asking */
static int mdns_open(uint32_t ip, int port) {               /* port 5353: also hears what is sent to everyone */
    int fd = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0), one = 1, ttl = 255;
    if (fd < 0) return -1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);                /* discfw's mdnsd has the port too */
#ifdef SO_REUSEPORT
    setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof one);
#endif
    struct sockaddr_in me = {0};
    me.sin_family = AF_INET;
    me.sin_port = htons((uint16_t)port);
    if (bind(fd, (void *)&me, sizeof me) < 0) {
        if (port) logf_("mDNS: port %d: %s", port, strerror(errno));
        close(fd);
        return -1;
    }
    struct ip_mreq g;
    g.imr_multiaddr.s_addr = inet_addr("224.0.0.251");
    g.imr_interface.s_addr = ip;
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &g.imr_interface, sizeof g.imr_interface);
    setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof ttl);
    if (port && setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &g, sizeof g) < 0) logf_("mDNS: can't listen: %s", strerror(errno));
    return fd;
}
static int mdns_send(int fd, const pkt_t *p) {
    struct sockaddr_in g = {0};
    g.sin_family = AF_INET;
    g.sin_port = htons(MDNS_PORT);
    g.sin_addr.s_addr = inet_addr("224.0.0.251");
    return sendto(fd, p->b, (size_t)p->n, 0, (void *)&g, sizeof g) == p->n ? 0 : -1;
}
static void mdns_ask(const int fd[2], const char *name, int type) {
    for (int i = 0; i < 2; i++) if (fd[i] >= 0) {
        pkt_t p;
        pk_head(&p, 0, 0, 1, 0, 0);
        pk_name(&p, name);
        pk16(&p, (unsigned)type);
        pk16(&p, i == 0 ? 0x8001 : 1);                       /* from a port of our own, the answer comes straight back */
        if (mdns_send(fd[i], &p) < 0 && i == 0) logf_("mDNS: can't ask: %s", strerror(errno));
    }
}
typedef struct {
    char name[256], target[256], path[64];
    int port;
    uint32_t from;
} inst_t;
typedef struct {
    inst_t in[4];
    int nin;
    char an[32][128];
    uint32_t a[32];
    int na;
} heard_t;
static inst_t *heard_inst(heard_t *h, const char *name) {
    for (int i = 0; i < h->nin; i++) if (!strcasecmp(h->in[i].name, name)) return &h->in[i];
    if (h->nin >= 4) return NULL;
    inst_t *x = &h->in[h->nin++];
    memset(x, 0, sizeof *x);
    snprintf(x->name, sizeof x->name, "%s", name);
    return x;
}
static uint32_t heard_addr(const heard_t *h, const char *name) {
    for (int i = 0; i < h->na; i++) if (!strcasecmp(h->an[i], name)) return h->a[i];
    return 0;
}
static int ends_with(const char *s, const char *e) {
    size_t a = strlen(s), b = strlen(e);
    return a > b && !strcasecmp(s + a - b, e);
}
static void heard_packet(heard_t *h, const uint8_t *m, int n, uint32_t from) {
    if (n < 12 || !(m[2] & 0x80)) return;                    /* answers only */
    int qd = m[4] << 8 | m[5], rn = (m[6] << 8 | m[7]) + (m[8] << 8 | m[9]) + (m[10] << 8 | m[11]), o = 12;
    char nm[256];
    for (int i = 0; i < qd; i++) {
        o = dns_name(m, n, o, nm, sizeof nm);
        if (o < 0) return;
        o += 4;
    }
    rr_t r;
    for (int i = 0; i < rn && rr_next(m, n, &o, &r); i++) {
        if (!r.ttl) continue;                                /* "goodbye" */
        if (r.type == RR_PTR && !strcasecmp(r.nm, SRV_TYPE)) {
            if (dns_name(m, n, r.rd, nm, sizeof nm) > 0) heard_inst(h, nm);
        } else if (r.type == RR_SRV && r.rl >= 7 && ends_with(r.nm, "." SRV_TYPE)) {
            inst_t *x = heard_inst(h, r.nm);
            if (x && dns_name(m, n, r.rd + 6, x->target, sizeof x->target) > 0) {
                x->port = m[r.rd + 4] << 8 | m[r.rd + 5];
                x->from = from;
            }
        } else if (r.type == RR_TXT && ends_with(r.nm, "." SRV_TYPE)) {
            inst_t *x = heard_inst(h, r.nm);
            for (int p = r.rd; x && p < r.rd + r.rl; p += 1 + m[p]) {
                int l = m[p];
                if (p + 1 + l > r.rd + r.rl) break;
                if (l > 6 && l - 5 < (int)sizeof x->path && !memcmp(m + p + 1, "path=/", 6)) {
                    int ok = 1;
                    for (int k = 5; k < l; k++) if (m[p + 1 + k] <= 32 || m[p + 1 + k] > 126) ok = 0;
                    if (ok) snprintf(x->path, sizeof x->path, "%.*s", l - 5, (const char *)m + p + 6);
                }
            }
        } else if (r.type == RR_A && r.rl == 4 && h->na < 32 && strlen(r.nm) < 128) {
            memcpy(&h->a[h->na], m + r.rd, 4);
            snprintf(h->an[h->na++], 128, "%.127s", r.nm);
        }
    }
}
static int found_add(found_t *out, int n, int max, uint32_t ip, int port, const char *path) {
    char h[64];
    if (n >= max || !ip_usable(ip) || port < 1) return n;
    ip_str(ip, h, sizeof h);
    for (int i = 0; i < n; i++) if (!strcmp(out[i].host, h) && out[i].port == port) return n;
    snprintf(out[n].host, sizeof out[n].host, "%s", h);
    snprintf(out[n].path, sizeof out[n].path, "%s", path && path[0] ? path : "/sendspin");
    out[n].port = port;
    return n + 1;
}
/* what arrives on either socket within `ms` */
static void mdns_wait(const int fd[2], heard_t *h, int ms) {
    struct pollfd p[2] = { { fd[0], POLLIN, 0 }, { fd[1], POLLIN, 0 } };
    if (poll(p, 2, ms) <= 0) return;
    for (int i = 0; i < 2; i++) for (int k = 0; k < 32 && fd[i] >= 0; k++) {
        uint8_t m[4096];
        struct sockaddr_in from;
        socklen_t fl = sizeof from;
        int n = (int)recvfrom(fd[i], m, sizeof m, 0, (void *)&from, &fl);
        if (n <= 0) break;
        heard_packet(h, m, n, from.sin_addr.s_addr);
    }
}
/* the Sendspin servers on this network; 0 when none answered within 3 s */
static int mdns_servers(uint32_t ip, found_t *out, int max) {
    static heard_t h;
    memset(&h, 0, sizeof h);
    int fd[2] = { mdns_open(ip, 0), mdns_open(ip, MDNS_PORT) }, n = 0;
    long long start = now_us(), next = start, first = 0;
    for (int tries = 0; !g_stop && now_us() < start + 3000000 && !(first && now_us() > first + 250000); ) {
        if (now_us() >= next) {
            if (tries < 3) mdns_ask(fd, SRV_TYPE, RR_PTR);
            for (int i = 0; i < h.nin; i++) {                /* an answer without the details: ask for those */
                if (!h.in[i].port) mdns_ask(fd, h.in[i].name, RR_SRV);
                else if (!heard_addr(&h, h.in[i].target)) mdns_ask(fd, h.in[i].target, RR_A);
            }
            next = now_us() + 700000;
            tries++;
        }
        int had = h.nin;
        mdns_wait(fd, &h, 100);
        if (h.nin > had) next = now_us() + 100000;
        for (int i = 0; i < h.nin && !first; i++) if (h.in[i].port && heard_addr(&h, h.in[i].target)) first = now_us();
    }
    for (int i = 0; i < 2; i++) if (fd[i] >= 0) close(fd[i]);
    for (int i = 0; i < h.nin; i++) if (h.in[i].port)
        for (int k = 0; k < h.na; k++) if (!strcasecmp(h.an[k], h.in[i].target)) n = found_add(out, n, max, h.a[k], h.in[i].port, h.in[i].path);
    /* the address it gave may be one only its own machine knows (a container's): whoever answered comes next */
    for (int i = 0; i < h.nin; i++) if (h.in[i].port) n = found_add(out, n, max, h.in[i].from, h.in[i].port, h.in[i].path);
    return n;
}
static uint32_t mdns_host(uint32_t ip, const char *name) {  /* "homeassistant.local" -> its address, 0 unknown */
    static heard_t h;
    memset(&h, 0, sizeof h);
    int fd[2] = { mdns_open(ip, 0), mdns_open(ip, MDNS_PORT) };
    long long start = now_us(), next = start;
    uint32_t a = 0;
    while (!g_stop && !a && now_us() < start + 2500000) {
        if (now_us() >= next) {
            mdns_ask(fd, name, RR_A);
            next = now_us() + 700000;
        }
        mdns_wait(fd, &h, 100);
        a = heard_addr(&h, name);
        if (!a) h.na = 0;                                    /* room for the next ones */
    }
    for (int i = 0; i < 2; i++) if (fd[i] >= 0) close(fd[i]);
    return a;
}

/* ---------------------------------------------------------------- the last resort: who has the Sendspin port open? */
static int net_search(uint32_t ip, uint32_t mask, found_t *out, int max) {
    uint32_t me = ntohl(ip), m = ntohl(mask);
    if (m < 0xFFFFFF00) m = 0xFFFFFF00;                       /* a larger network: only the Disc's own 254 neighbours */
    uint32_t a = (me & m) + 1, end = (me | ~m), n = 0;
    if (!((me >> 24) == 10 || (me >> 20) == 0xAC1 || (me >> 16) == 0xC0A8)) return 0;       /* home networks only */
    while (a < end && !g_stop) {
        struct pollfd p[32];
        uint32_t at[32];
        int k = 0;
        for (; a < end && k < 32; a++) {
            if (a == me) continue;
            int fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
            if (fd < 0) break;
            struct sockaddr_in s = {0};
            s.sin_family = AF_INET;
            s.sin_port = htons(SS_SERVER_PORT);
            s.sin_addr.s_addr = htonl(a);
            if (connect(fd, (void *)&s, sizeof s) < 0 && errno != EINPROGRESS) {
                close(fd);
                continue;
            }
            p[k].fd = fd;
            p[k].events = POLLOUT;
            at[k++] = htonl(a);
        }
        if (!k) break;
        long long until = now_us() + 400000;
        for (int left = k; left > 0; ) {
            int ms = (int)((until - now_us()) / 1000);
            if (ms <= 0 || poll(p, (nfds_t)k, ms) <= 0) break;
            for (int i = 0; i < k; i++) if (p[i].fd >= 0 && p[i].revents) {
                int e = 1;
                socklen_t el = sizeof e;
                getsockopt(p[i].fd, SOL_SOCKET, SO_ERROR, &e, &el);
                if (!e) n = (uint32_t)found_add(out, (int)n, max, at[i], SS_SERVER_PORT, NULL);
                close(p[i].fd);
                p[i].fd = -1;
                left--;
            }
        }
        for (int i = 0; i < k; i++) if (p[i].fd >= 0) close(p[i].fd);
    }
    return (int)n;
}

/* ---------------------------------------------------------------- mDNS: announcing the Disc as a player */
typedef struct {
    int fd;                                                /* the mDNS port, -1 not announcing */
    int lfd;                                               /* the port Music Assistant connects to */
    uint32_t ip;
    char inst[96], host[64], name[72];
    int said;
    long long next, ipcheck;
} adv_t;
/* our records, as an announcement (`leg` NULL) or an answer to an old-style resolver, which wants its question back */
static void adv_say(adv_t *a, int bye, const struct sockaddr_in *leg, const uint8_t *q, int qn, unsigned id) {
    pkt_t p, d;
    unsigned cls = leg ? 1 : 0x8001;                         /* "forget what you had" */
    uint32_t ttl = bye ? 0 : leg ? 10 : 120;
    pk_head(&p, leg ? id : 0, 0x8400, leg ? 1 : 0, 4, 0);
    if (leg) pk(&p, q, qn);
    for (int i = 0; i < 4; i++) {
        d.n = 0;
        if (i == 0) pk_name(&d, a->inst);
        else if (i == 1) {
            pk16(&d, 0);
            pk16(&d, 0);
            pk16(&d, SS_CLIENT_PORT);
            pk_name(&d, a->host);
        } else if (i == 2) {
            char t[96];
            pk_label(&d, "path=/sendspin", 14);
            pk_label(&d, t, snprintf(t, sizeof t, "name=%.58s", a->name));
        } else pk(&d, &a->ip, 4);
        pk_name(&p, i == 0 ? CLI_TYPE : i == 3 ? a->host : a->inst);
        pk16(&p, i == 0 ? RR_PTR : i == 1 ? RR_SRV : i == 2 ? RR_TXT : RR_A);
        pk16(&p, i == 0 ? 1 : cls);
        pk16(&p, ttl >> 16);
        pk16(&p, ttl & 0xFFFF);
        pk16(&p, (unsigned)d.n);
        pk(&p, d.b, d.n);
    }
    if (leg) sendto(a->fd, p.b, (size_t)p.n, 0, (const void *)leg, sizeof *leg);
    else if (mdns_send(a->fd, &p) < 0) logf_("mDNS: can't announce: %s", strerror(errno));
}
static void adv_close(adv_t *a) {
    if (a->fd >= 0) {
        adv_say(a, 1, NULL, NULL, 0, 0);
        close(a->fd);
        logf_("not announcing any more");
    }
    if (a->lfd >= 0) close(a->lfd);
    a->fd = a->lfd = -1;
}
static int adv_open(adv_t *a, uint32_t ip, const char *name, const uint8_t key[32]) {
    if (a->fd >= 0 && a->ip == ip) return 0;
    adv_close(a);
    a->ip = ip;
    snprintf(a->host, sizeof a->host, "disco-%02x%02x%02x%02x.local", key[0], key[1], key[2], key[3]);
    snprintf(a->inst, sizeof a->inst, "Snowsky Disc %02x%02x%02x%02x." CLI_TYPE, key[0], key[1], key[2], key[3]);
    text_copy(a->name, 59, name);
    a->lfd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    int one = 1;
    setsockopt(a->lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in me = {0};
    me.sin_family = AF_INET;
    me.sin_addr.s_addr = ip;
    me.sin_port = htons(SS_CLIENT_PORT);
    if (a->lfd < 0 || bind(a->lfd, (void *)&me, sizeof me) < 0 || listen(a->lfd, 4) < 0) {
        logf_("can't listen on port %d: %s", SS_CLIENT_PORT, strerror(errno));
        if (a->lfd >= 0) close(a->lfd);
        a->lfd = -1;
        return -1;
    }
    a->fd = mdns_open(ip, MDNS_PORT);
    if (a->fd < 0) {
        close(a->lfd);
        a->lfd = -1;
        return -1;
    }
    a->said = 0;
    a->next = 0;
    a->ipcheck = now_us() + 5000000;
    char s[32];
    ip_str(ip, s, sizeof s);
    logf_("announcing \"%s\" at %s:%d", a->name, s, SS_CLIENT_PORT);
    return 0;
}
/* announces when due and answers questions; call it often. -1: the Disc's address changed */
static int adv_tick(adv_t *a) {
    if (a->fd < 0) return 0;
    long long now = now_us();
    if (now >= a->ipcheck) {
        a->ipcheck = now + 5000000;
        if (net_ip(NULL) != a->ip) return -1;
    }
    if (now >= a->next) {
        adv_say(a, 0, NULL, NULL, 0, 0);
        a->said++;
        a->next = now + (a->said < 4 ? 1000000LL << (a->said - 1) : 60000000);      /* 1, 2, 4 s, then each minute (they live two) */
    }
    for (int k = 0; k < 32; k++) {
        uint8_t m[4096];
        char nm[256];
        struct sockaddr_in from;
        socklen_t fl = sizeof from;
        int n = (int)recvfrom(a->fd, m, sizeof m, 0, (void *)&from, &fl);
        if (n <= 0) break;
        if (n < 12 || (m[2] & 0x80)) continue;               /* questions only */
        int qd = m[4] << 8 | m[5], o = 12;
        for (int i = 0; i < qd; i++) {
            o = dns_name(m, n, o, nm, sizeof nm);
            if (o < 0 || o + 4 > n) break;
            int type = m[o] << 8 | m[o + 1];
            o += 4;
            int any = type == RR_ANY;
            if (!((!strcasecmp(nm, CLI_TYPE) && (any || type == RR_PTR)) || (!strcasecmp(nm, a->inst) && (any || type == RR_SRV || type == RR_TXT)) ||
                  (!strcasecmp(nm, a->host) && (any || type == RR_A)))) continue;
            if (ntohs(from.sin_port) == MDNS_PORT) adv_say(a, 0, NULL, NULL, 0, 0);
            else {
                pkt_t q;                                       /* the question, written out: the original may use compression */
                q.n = 0;
                pk_name(&q, nm);
                pk16(&q, (unsigned)type);
                pk16(&q, 1);
                adv_say(a, 0, &from, q.b, q.n, (unsigned)(m[0] << 8 | m[1]));
            }
            break;
        }
    }
    return 0;
}

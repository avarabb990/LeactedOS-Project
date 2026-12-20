/* alpinenet.c - a tiny user-mode gateway for the Alpine VM (a bit like QEMU's "-nic user").
 *
 * The guest has a virtio-net card (10.0.2.15).  This file plays the router 10.0.2.2 and the DNS server 10.0.2.3:
 *   ARP    answered for 10.0.2.2 / 10.0.2.3
 *   ICMP   echo to the gateway is answered (pings to the internet are NOT possible: apps only get TCP and DNS)
 *   DNS    A queries are resolved with the OS resolver (api->dns_lookup); AAAA gets an empty answer
 *   TCP    every connection the guest opens is mapped to an OS connection (api->tcp_*); this file is the TCP
 *          endpoint towards the guest.  The link to the guest is a lossless in-memory queue, so there are no
 *          retransmissions in that direction: data is only sent while the guest has room (virtio buffer + window).
 * Everything else (UDP other than DNS, IPv6, ...) is dropped.
 */
#include <stdint.h>
#include <string.h>
#include "leact.h"
#include "vm_machine.h"
#include "alpinenet.h"

#define GUEST_IP 0x0A00020Fu
#define GW_IP    0x0A000202u
#define DNS_IP   0x0A000203u
static const uint8_t GW_MAC[6] = {0x52, 0x55, 10, 0, 2, 2};

static const struct leact_api *A;
static VM *vm;

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] << 8 | p[1]); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
static void wr16(uint8_t *p, uint16_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }
static void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }

static uint32_t csum_add(uint32_t sum, const uint8_t *p, int n) {
    for (; n > 1; n -= 2, p += 2) sum += (uint32_t)(p[0] << 8 | p[1]);
    if (n) sum += (uint32_t)(p[0] << 8);
    return sum;
}
static uint16_t csum_fin(uint32_t sum) { while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16); return (uint16_t)~sum; }

static uint8_t guest_mac[6]; static int have_guest_mac;
static uint8_t txf[1600];
static uint32_t ip_id;

static void deliver(const uint8_t *f, int n) { if (vm_net_can_rx(vm)) vm_net_rx(vm, f, n); }

/* ethernet + ip header in txf, returns the offset of the payload (34) */
static int build_ip(uint8_t proto, uint32_t src, uint32_t dst, int plen) {
    uint8_t *f = txf;
    memcpy(f, guest_mac, 6); memcpy(f + 6, GW_MAC, 6); wr16(f + 12, 0x0800);
    uint8_t *ip = f + 14;
    ip[0] = 0x45; ip[1] = 0; wr16(ip + 2, (uint16_t)(20 + plen)); wr16(ip + 4, (uint16_t)ip_id++); wr16(ip + 6, 0x4000);
    ip[8] = 64; ip[9] = proto; wr16(ip + 10, 0); wr32(ip + 12, src); wr32(ip + 16, dst);
    wr16(ip + 10, csum_fin(csum_add(0, ip, 20)));
    return 34;
}

/* ---------------------------------------------------------------- ARP / ICMP */
static void arp_in(const uint8_t *f, int n) {
    if (n < 42 || rd16(f + 14) != 1 || rd16(f + 16) != 0x0800 || rd16(f + 20) != 1) return;      /* ethernet/ipv4 request */
    uint32_t target = rd32(f + 38);
    memcpy(guest_mac, f + 22, 6); have_guest_mac = 1;
    if (target != GW_IP && target != DNS_IP) return;
    uint8_t r[42];
    memcpy(r, f + 6, 6); memcpy(r + 6, GW_MAC, 6); wr16(r + 12, 0x0806);
    wr16(r + 14, 1); wr16(r + 16, 0x0800); r[18] = 6; r[19] = 4; wr16(r + 20, 2);
    memcpy(r + 22, GW_MAC, 6); wr32(r + 28, target);
    memcpy(r + 32, f + 22, 6); wr32(r + 38, rd32(f + 28));
    deliver(r, 42);
}
static void icmp_in(const uint8_t *ip, int ipl, uint32_t src, uint32_t dst) {
    if (ipl < 28 || ip[20] != 8) return;                                  /* echo request */
    if (dst != GW_IP && dst != DNS_IP) return;                            /* the internet can't be pinged from here */
    int plen = ipl - 20; if (plen > 1400) return;
    int o = build_ip(1, dst, src, plen);
    memcpy(txf + o, ip + 20, (size_t)plen);
    txf[o] = 0; wr16(txf + o + 2, 0);
    wr16(txf + o + 2, csum_fin(csum_add(0, txf + o, plen)));
    deliver(txf, o + plen);
}

/* ---------------------------------------------------------------- DNS */
#define NDNS 4
struct dq { int used; uint32_t t; uint16_t id, gport; uint16_t qlen; uint8_t q[300]; char name[128]; };
static struct dq dq[NDNS];

static void dns_reply(const struct dq *d, int rcode, int has_ip, uint32_t ip) {
    int plen = 8 + 12 + d->qlen + (has_ip ? 16 : 0);
    int o = build_ip(17, DNS_IP, GUEST_IP, plen);
    uint8_t *u = txf + o;
    wr16(u, 53); wr16(u + 2, d->gport); wr16(u + 4, (uint16_t)plen); wr16(u + 6, 0);
    uint8_t *p = u + 8;
    wr16(p, d->id); wr16(p + 2, (uint16_t)(0x8180 | rcode)); wr16(p + 4, 1); wr16(p + 6, has_ip ? 1 : 0); wr16(p + 8, 0); wr16(p + 10, 0);
    memcpy(p + 12, d->q, d->qlen);
    if (has_ip) {
        uint8_t *a = p + 12 + d->qlen;
        wr16(a, 0xC00C); wr16(a + 2, 1); wr16(a + 4, 1); wr32(a + 6, 60); wr16(a + 10, 4); wr32(a + 12, ip);
    }
    deliver(txf, o + plen);
}
static void dns_in(const uint8_t *u, int ul, uint16_t sport) {
    if (ul < 8 + 12 + 5) return;
    const uint8_t *p = u + 8; int pl = ul - 8;
    if ((p[2] & 0x80) || rd16(p + 4) != 1) return;                         /* not a plain one-question query */
    int o = 12, nl = 0; char name[128];
    while (o < pl) {
        int l = p[o++];
        if (l == 0) break;
        if (l > 63 || o + l > pl || nl + l + 2 > (int)sizeof name) return;
        if (nl) name[nl++] = '.';
        for (int i = 0; i < l; i++) { char c = (char)p[o + i]; name[nl++] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c; }
        o += l;
    }
    name[nl] = 0;
    if (o + 4 > pl || !nl) return;
    int qend = o + 4, qtype = rd16(p + o);
    if (qend - 12 > (int)sizeof dq[0].q) return;
    struct dq t; memset(&t, 0, sizeof t);
    t.id = rd16(p); t.gport = sport; t.qlen = (uint16_t)(qend - 12); memcpy(t.q, p + 12, t.qlen);
    if (qtype != 1) { dns_reply(&t, 0, 0, 0); return; }                    /* AAAA etc.: "no such record", the guest then uses IPv4 */
    for (int i = 0; i < NDNS; i++) if (dq[i].used && dq[i].id == t.id && dq[i].gport == sport) return;   /* a retry of a pending query */
    for (int i = 0; i < NDNS; i++) if (!dq[i].used) {
        dq[i] = t; dq[i].used = 1; dq[i].t = A->ticks();
        memcpy(dq[i].name, name, (size_t)nl + 1);
        return;
    }
}
static void dns_poll(void) {
    for (int i = 0; i < NDNS; i++) if (dq[i].used) {
        uint32_t ip = 0;
        int r = A->dns_lookup(dq[i].name, &ip);
        if (r == 1) { dns_reply(&dq[i], 0, 1, ip); dq[i].used = 0; }
        else if (r < 0) { dns_reply(&dq[i], 3, 0, 0); dq[i].used = 0; }
        else if (A->ticks() - dq[i].t > 1200) dq[i].used = 0;              /* 12 s: give up, the guest asks again */
        return;                                                             /* the OS resolves one name at a time */
    }
}

/* ---------------------------------------------------------------- TCP */
#define STAGE 16384
enum { C_FREE, C_CONNECTING, C_SYNACK, C_EST };
struct conn {
    int st, h;
    uint32_t rip; uint16_t gport, rport;
    uint32_t iss, s_nxt, s_una, g_next; uint32_t g_wnd;
    uint32_t t_act; int tries;
    int fin_g, fin_s, closed_k;
    int stage_len; uint8_t stage[STAGE];
};
#define NCONN 4
static struct conn cn[NCONN];

static void tcp_seg(const struct conn *c, uint8_t flags, uint32_t seq, uint32_t ack, const uint8_t *data, int dlen, int mss_opt) {
    int hl = mss_opt ? 24 : 20;
    int o = build_ip(6, c->rip, GUEST_IP, hl + dlen);
    uint8_t *t = txf + o;
    wr16(t, c->rport); wr16(t + 2, c->gport); wr32(t + 4, seq); wr32(t + 8, ack);
    t[12] = (uint8_t)(hl << 2); t[13] = flags;
    uint32_t win = STAGE - (uint32_t)c->stage_len; if (win > 65535) win = 65535;
    wr16(t + 14, (uint16_t)win); wr16(t + 16, 0); wr16(t + 18, 0);
    if (mss_opt) { t[20] = 2; t[21] = 4; wr16(t + 22, 1460); }
    if (dlen) memcpy(t + hl, data, (size_t)dlen);
    uint8_t ph[12]; wr32(ph, c->rip); wr32(ph + 4, GUEST_IP); ph[8] = 0; ph[9] = 6; wr16(ph + 10, (uint16_t)(hl + dlen));
    wr16(t + 16, csum_fin(csum_add(csum_add(0, ph, 12), t, hl + dlen)));
    deliver(txf, o + hl + dlen);
}
static void conn_free(struct conn *c) { if (c->st != C_FREE && c->h >= 0 && !c->closed_k) A->tcp_close(c->h); c->st = C_FREE; }
static struct conn *conn_find(uint16_t gport, uint32_t rip, uint16_t rport) {
    for (int i = 0; i < NCONN; i++) if (cn[i].st != C_FREE && cn[i].gport == gport && cn[i].rip == rip && cn[i].rport == rport) return &cn[i];
    return 0;
}
static void rst_for(uint32_t rip, uint16_t rport, uint16_t gport, uint32_t seq, uint32_t ack, int with_ack) {
    struct conn tmp; memset(&tmp, 0, sizeof tmp); tmp.rip = rip; tmp.rport = rport; tmp.gport = gport;
    tcp_seg(&tmp, (uint8_t)(with_ack ? 0x14 : 0x04), seq, ack, 0, 0, 0);
}

static void tcp_in(const uint8_t *ip, int ipl, uint32_t src, uint32_t dst) {
    if (ipl < 40 || src != GUEST_IP) return;
    const uint8_t *t = ip + 20; int tl = ipl - 20;
    int hl = (t[12] >> 4) * 4;
    if (hl < 20 || hl > tl) return;
    uint16_t gport = rd16(t), rport = rd16(t + 2);
    uint32_t seq = rd32(t + 4), ack = rd32(t + 8); uint8_t fl = t[13]; uint32_t win = rd16(t + 14);
    const uint8_t *data = t + hl; int dlen = tl - hl;
    struct conn *c = conn_find(gport, dst, rport);

    if (fl & 0x04) { if (c) conn_free(c); return; }                        /* RST */
    if ((fl & 0x02) && !(fl & 0x10)) {                                     /* SYN */
        if (c) { if (c->st == C_SYNACK) tcp_seg(c, 0x12, c->iss, c->g_next, 0, 0, 1); return; }
        if (!A->net_up()) { rst_for(dst, rport, gport, 0, seq + 1, 1); return; }
        for (int i = 0; i < NCONN; i++) if (cn[i].st == C_FREE) {
            c = &cn[i]; memset(c, 0, sizeof *c);
            c->h = A->tcp_connect(dst, rport);
            if (c->h < 0) { c->st = C_FREE; break; }
            c->st = C_CONNECTING; c->rip = dst; c->rport = rport; c->gport = gport; c->g_next = seq + 1;
            c->iss = A->ticks() * 2654435761u + 12345u; c->s_nxt = c->iss; c->s_una = c->iss; c->g_wnd = 0; c->t_act = A->ticks();
            return;
        }
        rst_for(dst, rport, gport, 0, seq + 1, 1);                         /* no free connection */
        return;
    }
    if (!c) { if (!(fl & 0x04)) rst_for(dst, rport, gport, (fl & 0x10) ? ack : 0, seq + dlen + ((fl & 3) ? 1 : 0), !(fl & 0x10)); return; }
    c->t_act = A->ticks();
    if (c->st == C_SYNACK) {
        if ((fl & 0x10) && ack == c->iss + 1) { c->st = C_EST; c->s_nxt = c->iss + 1; c->s_una = ack; }
        else return;
    }
    if (c->st != C_EST) return;
    if (fl & 0x10) { if ((int32_t)(ack - c->s_una) > 0 && (int32_t)(ack - c->s_nxt) <= 0) c->s_una = ack; c->g_wnd = win; }
    int need_ack = 0;
    if (dlen > 0 || (fl & 0x01)) {
        if (seq == c->g_next) {
            int room = STAGE - c->stage_len, take = dlen < room ? dlen : room;
            if (take > 0) { memcpy(c->stage + c->stage_len, data, (size_t)take); c->stage_len += take; c->g_next += (uint32_t)take; }
            if ((fl & 0x01) && take == dlen && !c->fin_g) { c->fin_g = 1; c->g_next++; }
        }
        need_ack = 1;                                                       /* also a duplicate ACK for out-of-order data */
    }
    if (need_ack) tcp_seg(c, 0x10, c->s_nxt, c->g_next, 0, 0, 0);
}

static void tcp_poll(void) {
    uint32_t now = A->ticks();
    for (int i = 0; i < NCONN; i++) {
        struct conn *c = &cn[i];
        if (c->st == C_FREE) continue;
        if (c->st == C_CONNECTING) {
            int s = A->tcp_state(c->h);
            if (s == 1) { c->st = C_SYNACK; c->t_act = now; c->tries = 0; tcp_seg(c, 0x12, c->iss, c->g_next, 0, 0, 1); }
            else if (s == 2 || now - c->t_act > 2500) { rst_for(c->rip, c->rport, c->gport, 0, c->g_next, 1); conn_free(c); }
            continue;
        }
        if (c->st == C_SYNACK) {
            if (now - c->t_act > 100) { c->t_act = now; if (++c->tries > 5) conn_free(c); else tcp_seg(c, 0x12, c->iss, c->g_next, 0, 0, 1); }
            continue;
        }
        /* established: guest -> internet */
        if (c->stage_len > 0 && !c->closed_k) {
            int n = A->tcp_send(c->h, c->stage, c->stage_len);
            if (n < 0) { rst_for(c->rip, c->rport, c->gport, c->s_nxt, c->g_next, 1); conn_free(c); continue; }
            if (n > 0) { memmove(c->stage, c->stage + n, (size_t)(c->stage_len - n)); c->stage_len -= n; if (c->stage_len == 0 || n > 1000) tcp_seg(c, 0x10, c->s_nxt, c->g_next, 0, 0, 0); }
        }
        if (c->fin_g && c->stage_len == 0 && !c->closed_k) { A->tcp_close(c->h); c->closed_k = 1; }
        /* internet -> guest */
        static uint8_t buf[1460];
        while (!c->fin_s && vm_net_can_rx(vm)) {
            uint32_t inflight = c->s_nxt - c->s_una;
            if (inflight >= c->g_wnd) break;
            int want = (int)(c->g_wnd - inflight); if (want > 1460) want = 1460;
            int n = A->tcp_recv(c->h, buf, want);
            if (n <= 0) break;
            tcp_seg(c, 0x18, c->s_nxt, c->g_next, buf, n, 0); c->s_nxt += (uint32_t)n;
        }
        if (!c->fin_s && A->tcp_eof(c->h) && vm_net_can_rx(vm)) {
            tcp_seg(c, 0x11, c->s_nxt, c->g_next, 0, 0, 0); c->s_nxt++; c->fin_s = 1;
        }
        if (c->fin_s && c->fin_g && c->s_una == c->s_nxt && c->stage_len == 0) { conn_free(c); continue; }
        if (c->fin_s && c->s_una == c->s_nxt && now - c->t_act > 3000) { conn_free(c); continue; }   /* the guest never closed its side */
        if (now - c->t_act > 30000) { rst_for(c->rip, c->rport, c->gport, c->s_nxt, c->g_next, 1); conn_free(c); }  /* 5 minutes of silence */
    }
}

/* ---------------------------------------------------------------- glue */
void anet_init(const struct leact_api *api, VM *v) { A = api; vm = v; memset(cn, 0, sizeof cn); memset(dq, 0, sizeof dq); have_guest_mac = 0; }

void anet_guest_frame(const uint8_t *f, int n) {
    if (n < 14) return;
    if (!have_guest_mac) { memcpy(guest_mac, f + 6, 6); have_guest_mac = 1; }
    uint16_t type = rd16(f + 12);
    if (type == 0x0806) { arp_in(f, n); return; }
    if (type != 0x0800 || n < 34 || (f[14] >> 4) != 4) return;
    const uint8_t *ip = f + 14;
    int ihl = (ip[0] & 15) * 4, tot = rd16(ip + 2);
    if (ihl != 20 || tot < 20 || tot > n - 14) return;
    if (rd16(ip + 6) & 0x3FFF) return;                                      /* fragments are not supported */
    uint32_t src = rd32(ip + 12), dst = rd32(ip + 16);
    switch (ip[9]) {
    case 1: icmp_in(ip, tot, src, dst); break;
    case 6: tcp_in(ip, tot, src, dst); break;
    case 17:
        if (tot >= 28 && (dst == DNS_IP || dst == GW_IP) && rd16(ip + 22) == 53) dns_in(ip + 20, tot - 20, rd16(ip + 20));
        break;
    }
}
void anet_poll(void) { dns_poll(); tcp_poll(); }

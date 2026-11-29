/* tls.h - a TLS 1.2 client for LeactedOS (included by net.h, runs on top of the tcp_* calls).
 *
 *   Key exchange   ECDHE with X25519
 *   Ciphers        AES-128-GCM  (TLS_ECDHE_ECDSA_WITH_AES_128_GCM_SHA256, TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256)
 *   Certificates   X.509 chain checked against the built-in root store (roots.h, Mozilla list), RSA and
 *                  ECDSA P-256/P-384 signatures, host name (SAN) and validity dates (when the clock is set)
 *   Not supported  TLS 1.3, client certificates, session resumption, revocation checks, name constraints.
 *
 * Needs from the includer: tcp_read / tcp_write / tcp_eof / tcp_room, net_ms(), net_rand(), net_now()
 * (current UTC time as the number YYYYMMDDhhmmss, or 0 when the clock is not usable), net_parse_ip(), and tlscrypto.h.
 *
 * Use: tls_begin(sock, "host")  ->  call tls_step() until it returns 1 (open) or -1 (tls_err() says why)
 *      tls_write(data, n) / tls_read(buf, max) / tls_eof() / tls_close().
 */
#ifndef TLS_H
#define TLS_H
#include "tlscrypto.h"
#include "roots.h"

static int tls_verify = 1;                    /* 0: accept any certificate (encrypted but not authenticated) */

/* ------------------------------------------------------------------ DER */
struct tlv { const u8 *raw, *v; u32 rawl, l; u8 tag; };
static int asn_get(const u8 **pp, const u8 *end, struct tlv *t) {
    const u8 *p = *pp;
    if (end - p < 2) return 0;
    t->raw = p; t->tag = p[0];
    u32 l = p[1]; p += 2;
    if (l & 0x80) {
        u32 k = l & 0x7f;
        if (k == 0 || k > 3 || (u32)(end - p) < k) return 0;
        l = 0; while (k--) l = l << 8 | *p++;
    }
    if ((u32)(end - p) < l) return 0;
    t->v = p; t->l = l; t->rawl = (u32)(p + l - t->raw);
    *pp = p + l;
    return 1;
}
static int oid_is(const struct tlv *t, const char *hex) {       /* hex string of the OID content bytes */
    u32 n = 0; while (hex[n]) n++;
    if (t->tag != 6 || t->l != n / 2) return 0;
    for (u32 i = 0; i < t->l; i++) {
        u32 v = 0;
        for (int k = 0; k < 2; k++) { char c = hex[2 * i + (u32)k]; v = v << 4 | (u32)(c <= '9' ? c - '0' : (c | 32) - 'a' + 10); }
        if (t->v[i] != v) return 0;
    }
    return 1;
}
static u64 asn_time(const struct tlv *t) {
    if (t->tag != 0x17 && t->tag != 0x18) return 0;
    u32 n = t->l; const u8 *s = t->v;
    u32 dig = t->tag == 0x17 ? 12 : 14;
    if (n < dig + 1 || s[n - 1] != 'Z') return 0;
    u64 v = 0;
    for (u32 i = 0; i < dig; i++) { if (s[i] < '0' || s[i] > '9') return 0; v = v * 10 + (u64)(s[i] - '0'); }
    if (t->tag == 0x17) { u64 yy = v / 10000000000ULL; v += (yy < 50 ? 2000 : 1900) * 10000000000ULL; }
    return v;
}

/* ----------------------------------------------------------------- X.509 */
struct cert {
    const u8 *tbs, *issuer, *subject, *sig, *k1, *k2, *san;
    u32 tbsl, issl, subl, sigl, k1l, k2l, sanl;
    u64 nb, na;
    int sigalg, ktype, ca;                 /* sigalg: 1-3 RSA SHA-256/384/512, 4-6 ECDSA SHA-256/384/512; ktype: 1 RSA, 2 P-256, 3 P-384 */
};
static int x509_parse(const u8 *der, u32 n, struct cert *c) {
    memset(c, 0, sizeof *c);
    const u8 *p = der, *end = der + n; struct tlv t, tb, x;
    if (!asn_get(&p, end, &t) || t.tag != 0x30) return 0;
    const u8 *q = t.v, *qe = t.v + t.l;
    if (!asn_get(&q, qe, &tb) || tb.tag != 0x30) return 0;
    c->tbs = tb.raw; c->tbsl = tb.rawl;
    if (!asn_get(&q, qe, &x) || x.tag != 0x30) return 0;                       /* signatureAlgorithm */
    { const u8 *a = x.v; struct tlv o;
      if (!asn_get(&a, x.v + x.l, &o)) return 0;
      c->sigalg = oid_is(&o, "2a864886f70d01010b") ? 1 : oid_is(&o, "2a864886f70d01010c") ? 2 : oid_is(&o, "2a864886f70d01010d") ? 3 :
                  oid_is(&o, "2a8648ce3d040302") ? 4 : oid_is(&o, "2a8648ce3d040303") ? 5 : oid_is(&o, "2a8648ce3d040304") ? 6 : 0; }
    if (!asn_get(&q, qe, &x) || x.tag != 3 || x.l < 1) return 0;                 /* signature */
    c->sig = x.v + 1; c->sigl = x.l - 1;
    const u8 *r = tb.v, *re = tb.v + tb.l;
    if (!asn_get(&r, re, &x)) return 0;
    if (x.tag == 0xA0 && !asn_get(&r, re, &x)) return 0;                       /* version, then serial */
    if (!asn_get(&r, re, &x) || x.tag != 0x30) return 0;                       /* inner signature alg */
    if (!asn_get(&r, re, &x) || x.tag != 0x30) return 0;                       /* issuer */
    c->issuer = x.raw; c->issl = x.rawl;
    if (!asn_get(&r, re, &x) || x.tag != 0x30) return 0;                       /* validity */
    { const u8 *v = x.v; struct tlv a, b;
      if (!asn_get(&v, x.v + x.l, &a) || !asn_get(&v, x.v + x.l, &b)) return 0;
      c->nb = asn_time(&a); c->na = asn_time(&b); if (!c->nb || !c->na) return 0; }
    if (!asn_get(&r, re, &x) || x.tag != 0x30) return 0;                       /* subject */
    c->subject = x.raw; c->subl = x.rawl;
    if (!asn_get(&r, re, &x) || x.tag != 0x30) return 0;                       /* subjectPublicKeyInfo */
    { const u8 *s = x.v, *se = x.v + x.l; struct tlv alg, bits, o, par;
      if (!asn_get(&s, se, &alg) || alg.tag != 0x30 || !asn_get(&s, se, &bits) || bits.tag != 3 || bits.l < 2) return 0;
      const u8 *a = alg.v, *ae = alg.v + alg.l;
      if (!asn_get(&a, ae, &o)) return 0;
      if (oid_is(&o, "2a864886f70d010101")) {
          const u8 *k = bits.v + 1; struct tlv seq, nn, ee;
          if (!asn_get(&k, bits.v + bits.l, &seq) || seq.tag != 0x30) return 0;
          const u8 *k2 = seq.v;
          if (!asn_get(&k2, seq.v + seq.l, &nn) || nn.tag != 2 || !asn_get(&k2, seq.v + seq.l, &ee) || ee.tag != 2) return 0;
          c->ktype = 1; c->k1 = nn.v; c->k1l = nn.l; c->k2 = ee.v; c->k2l = ee.l;
          while (c->k1l && !*c->k1) { c->k1++; c->k1l--; }
      } else if (oid_is(&o, "2a8648ce3d0201") && asn_get(&a, ae, &par)) {
          if (oid_is(&par, "2a8648ce3d030107") && bits.l == 66 && bits.v[1] == 4) { c->ktype = 2; c->k1 = bits.v + 2; c->k1l = 64; }
          else if (oid_is(&par, "2b81040022") && bits.l == 98 && bits.v[1] == 4) { c->ktype = 3; c->k1 = bits.v + 2; c->k1l = 96; }
      } }
    while (r < re) {                                                           /* [1] [2] [3] */
        if (!asn_get(&r, re, &x)) return 0;
        if (x.tag != 0xA3) continue;
        const u8 *e = x.v; struct tlv seq, ext;
        if (!asn_get(&e, x.v + x.l, &seq) || seq.tag != 0x30) return 0;
        const u8 *ep = seq.v, *ee = seq.v + seq.l;
        while (ep < ee) {
            if (!asn_get(&ep, ee, &ext) || ext.tag != 0x30) return 0;
            const u8 *f = ext.v, *fe = ext.v + ext.l; struct tlv oid, val;
            if (!asn_get(&f, fe, &oid)) return 0;
            if (!asn_get(&f, fe, &val)) return 0;
            if (val.tag == 1 && !asn_get(&f, fe, &val)) return 0;                 /* critical flag */
            if (val.tag != 4) continue;
            if (oid_is(&oid, "551d11")) { c->san = val.v; c->sanl = val.l; }
            else if (oid_is(&oid, "551d13")) {
                const u8 *b = val.v; struct tlv bs, fl;
                if (asn_get(&b, val.v + val.l, &bs) && bs.tag == 0x30) { const u8 *g = bs.v; if (asn_get(&g, bs.v + bs.l, &fl) && fl.tag == 1 && fl.l == 1 && fl.v[0]) c->ca = 1; }
            }
        }
    }
    return 1;
}
static int x509_sig_ok(const struct cert *c, int ktype, const u8 *k1, u32 k1l, const u8 *k2, u32 k2l) {
    if (!c->sigalg || !ktype) return 0;
    int kind = (c->sigalg - 1) % 3 + 1;
    u8 h[64]; int hl = tc_hash(kind, c->tbs, c->tbsl, h);
    if (c->sigalg <= 3) return ktype == 1 && rsa_verify(k1, k1l, k2, k2l, kind, h, c->sig, c->sigl);
    if (ktype < 2) return 0;
    const u8 *s = c->sig; struct tlv seq, r, ss;
    if (!asn_get(&s, c->sig + c->sigl, &seq) || seq.tag != 0x30) return 0;
    const u8 *q = seq.v;
    if (!asn_get(&q, seq.v + seq.l, &r) || r.tag != 2 || !asn_get(&q, seq.v + seq.l, &ss) || ss.tag != 2) return 0;
    return ecdsa_verify(ktype, k1, k1l, h, (u32)hl, r.v, r.l, ss.v, ss.l);
}
static int host_match(const u8 *pat, u32 pl, const char *host) {
    u32 hl = 0; while (host[hl]) hl++;
    if (pl >= 2 && pat[0] == '*' && pat[1] == '.') {
        u32 d = 0; while (d < hl && host[d] != '.') d++;
        if (d == 0 || d >= hl) return 0;
        pat += 1; pl -= 1; host += d; hl -= d;                     /* compare ".example.com" parts */
    }
    if (pl != hl) return 0;
    for (u32 i = 0; i < pl; i++) { u8 a = pat[i], b = (u8)host[i]; if (a >= 'A' && a <= 'Z') a += 32; if (b >= 'A' && b <= 'Z') b += 32; if (a != b) return 0; }
    return 1;
}
static int cert_for_host(const struct cert *c, const char *host) {
    u32 ip = 0; int isip = net_parse_ip(host, &ip);
    const u8 *p = c->san, *end = c->san + c->sanl; struct tlv seq, g;
    if (!c->san || !asn_get(&p, end, &seq) || seq.tag != 0x30) return 0;
    const u8 *q = seq.v;
    while (asn_get(&q, seq.v + seq.l, &g)) {
        if (!isip && g.tag == 0x82 && host_match(g.v, g.l, host)) return 1;
        if (isip && g.tag == 0x87 && g.l == 4 && ((u32)g.v[0] << 24 | (u32)g.v[1] << 16 | (u32)g.v[2] << 8 | g.v[3]) == ip) return 1;
    }
    return 0;
}

/* ------------------------------------------------------------ root store */
static u8 tls_uroots[4096]; static u32 tls_uroots_len;       /* roots added at run time */
static int tls_root_try_blob(const u8 *b, u32 n, const u8 *h8, const struct cert *c) {
    u32 o = 0;
    while (o + 11 <= n) {
        u32 l = (u32)b[o + 9] << 8 | b[o + 10]; int t = b[o + 8];
        if (o + 11 + l > n) break;
        if (!memcmp(b + o, h8, 8)) {
            const u8 *d = b + o + 11;
            if (t == 1 ? x509_sig_ok(c, 1, d + 1 + d[0], l - 1 - d[0], d + 1, d[0]) : x509_sig_ok(c, t, d, l, 0, 0)) return 1;
        }
        o += 11 + l;
    }
    return 0;
}
static int tls_root_try(const struct cert *c) {            /* is c signed by one of the trusted roots? */
    u8 h[32]; sha256(c->issuer, c->issl, h);
    return tls_root_try_blob(tls_roots, sizeof tls_roots, h, c) || tls_root_try_blob(tls_uroots, tls_uroots_len, h, c);
}
__attribute__((unused)) static int tls_add_root(const u8 *der, u32 n) {            /* trust one more root (DER certificate) */
    static struct cert c;
    if (!x509_parse(der, n, &c) || !c.ktype) return 0;
    u32 l = c.ktype == 1 ? 1 + c.k2l + c.k1l : c.k1l;
    if (tls_uroots_len + 11 + l > sizeof tls_uroots || (c.ktype == 1 && c.k2l > 8)) return 0;
    u8 *o = tls_uroots + tls_uroots_len, h[32]; sha256(c.subject, c.subl, h);
    memcpy(o, h, 8); o[8] = (u8)c.ktype; o[9] = (u8)(l >> 8); o[10] = (u8)l;
    if (c.ktype == 1) { o[11] = (u8)c.k2l; memcpy(o + 12, c.k2, c.k2l); memcpy(o + 12 + c.k2l, c.k1, c.k1l); }
    else memcpy(o + 11, c.k1, c.k1l);
    tls_uroots_len += 11 + l;
    return 1;
}
#define TLS_MAXCERT 10
static struct cert tls_cs[TLS_MAXCERT];
static const char *tls_chain_check(int n, const char *host) {
    if (!cert_for_host(&tls_cs[0], host)) return "Certificate is for a different site";
    u64 now = net_now();
    if (now) for (int i = 0; i < n; i++) {
        if (now < tls_cs[i].nb) return "Certificate is not valid yet (or the PC clock is wrong)";
        if (now > tls_cs[i].na) return "Certificate has expired (or the PC clock is wrong)";
    }
    int cur = 0; u32 used = 1;
    for (int depth = 0; depth < 8; depth++) {
        if (tls_root_try(&tls_cs[cur])) return 0;
        int nx = -1;
        for (int j = 0; j < n && nx < 0; j++) {
            struct cert *s = &tls_cs[j], *c = &tls_cs[cur];
            if ((used >> j) & 1 || s->subl != c->issl || memcmp(s->subject, c->issuer, c->issl) || !s->ca) continue;
            if (x509_sig_ok(c, s->ktype, s->k1, s->k1l, s->k2, s->k2l)) nx = j;
        }
        if (nx < 0) return "Certificate is not trusted (unknown issuer)";
        used |= 1u << nx; cur = nx;
    }
    return "Certificate chain too long";
}

/* ---------------------------------------------------------------- randomness */
static u8 tls_pool[32]; static u32 tls_rctr;
static u32 tls_tsc(void) { u32 lo, hi; __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi)); return lo ^ hi; }
static u32 tls_hwrand(void) {                    /* RDRAND when the CPU has it, else 0 */
    u32 a, b, c, d;
    __asm__ volatile("cpuid" : "=a"(a), "=b"(b), "=c"(c), "=d"(d) : "a"(1), "c"(0));
    if (!((c >> 30) & 1)) return 0;
    u32 v = 0; u8 ok = 0;
    __asm__ volatile("rdrand %0; setc %1" : "=r"(v), "=qm"(ok));
    return ok ? v : 0;
}
static void tls_rand(u8 *out, u32 n) {
    struct sha256 c; u8 t[32];
    for (u32 o = 0; o < n; o += 32) {
        u32 j[8];
        for (int i = 0; i < 8; i++) { u32 s = tls_tsc(); for (volatile int w = 0; w < 40 + (int)(s & 31); w++) { } j[i] = s ^ tls_tsc() << 7 ^ net_rand(); }
        sha256_init(&c); sha256_upd(&c, tls_pool, 32);
        tc_wr32(t, tls_rctr++); tc_wr32(t + 4, net_ms()); tc_wr32(t + 8, tls_hwrand()); tc_wr32(t + 12, net_rand());
        sha256_upd(&c, t, 16);
        for (int i = 0; i < 8; i++) { tc_wr32(t + 4 * (u32)i, j[i]); } sha256_upd(&c, t, 32);
        sha256_fin(&c, tls_pool);
        sha256_init(&c); sha256_upd(&c, tls_pool, 32); sha256_upd(&c, (const u8 *)"out", 3); sha256_fin(&c, t);
        for (u32 i = 0; i < 32 && o + i < n; i++) out[o + i] = t[i];
    }
}

/* ------------------------------------------------------------- TLS client */
enum { TS_IDLE, TS_HELLO, TS_FIN, TS_OPEN, TS_CLOSED, TS_ERR };
#define TLS_HS_MAX 49152
#define TLS_REC_MAX (16384 + 2048)
struct tlss {
    int sock, st, ems, suite, ccs_in, got_hello, got_cert, got_ske, got_done, secure, ktype;
    char err[72], host[100];
    u8 cr[32], sr[32], priv[48], spub[97], ms[48]; int group, publen;
    struct sha256 hh;
    struct gcm cg, sg; u8 civ[4], siv[4]; u64 cseq, sseq; int cenc, sdec;
    u8 kmod[512], kexp[8], kpt[96]; u32 kmodl, kexpl;
};
static struct tlss tls;
static u8 tls_hs[TLS_HS_MAX]; static u32 tls_hs_len;
static u8 tls_rec[5 + TLS_REC_MAX]; static u32 tls_rec_have;
static u8 tls_pt[TLS_REC_MAX]; static u32 tls_pt_len, tls_pt_off;
static u8 tls_tx[5 + 8 + 2048 + 16];
static const char *tls_err(void) { return tls.err; }
static int tls_fail(const char *m) {
    if (tls.st != TS_ERR) { u32 i = 0; while (m[i] && i < sizeof tls.err - 1) { tls.err[i] = m[i]; i++; } tls.err[i] = 0; }
    tls.st = TS_ERR; return -1;
}
static const char *tls_alert_text(int d) {
    switch (d) {
    case 10: return "Server: unexpected message"; case 20: return "Server: bad record MAC"; case 40: return "Server refused the handshake (no common settings)";
    case 42: return "Server: bad certificate"; case 47: return "Server: illegal parameter"; case 50: return "Server: decode error";
    case 51: return "Server: decrypt error"; case 70: return "Server needs a newer TLS version than 1.2"; case 71: return "Server: insecure parameters";
    case 80: return "Server: internal error"; case 112: return "Server does not know this host name"; default: return "TLS alert from the server";
    }
}
static const char *tls_suite_name(void) { return tls.suite == 0xC02F ? "ECDHE-RSA-AES128-GCM-SHA256" : tls.suite == 0xC02B ? "ECDHE-ECDSA-AES128-GCM-SHA256" : "(none)"; }
static void tls_put16(u8 *p, u32 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }

static int tls_send_rec(int type, const u8 *d, u32 n) {
    if (n > 2048 || tcp_room(tls.sock) < n + 5 + 24) return -1;
    u8 *o = tls_tx; o[0] = (u8)type; o[1] = 3; o[2] = 3;
    if (!tls.cenc) { tls_put16(o + 3, n); memcpy(o + 5, d, n); return tcp_write(tls.sock, o, (int)(n + 5)) == (int)(n + 5) ? 0 : -1; }
    u8 nonce[12], aad[13];
    memcpy(nonce, tls.civ, 4); tc_wr64(nonce + 4, tls.cseq);
    tc_wr64(aad, tls.cseq); aad[8] = (u8)type; aad[9] = 3; aad[10] = 3; tls_put16(aad + 11, n);
    tls_put16(o + 3, n + 24);
    memcpy(o + 5, nonce + 4, 8);
    gcm_seal(&tls.cg, nonce, aad, 13, d, n, o + 13, o + 13 + n);
    tls.cseq++;
    u32 tot = n + 24 + 5;
    return tcp_write(tls.sock, o, (int)tot) == (int)tot ? 0 : -1;
}
static void tls_hs_add(const u8 *d, u32 n) { sha256_upd(&tls.hh, d, n); }
static int tls_send_hs(int type, const u8 *body, u32 n) {         /* one handshake message in its own record, also hashed */
    u8 m[2048 + 4]; if (n > 2048) return -1;
    m[0] = (u8)type; m[1] = 0; m[2] = (u8)(n >> 8); m[3] = (u8)n; memcpy(m + 4, body, n);
    tls_hs_add(m, n + 4);
    return tls_send_rec(22, m, n + 4);
}
static int tls_is_ip(const char *h) { u32 ip; return net_parse_ip(h, &ip); }
static int tls_begin(int sock, const char *host) {
    memset(&tls, 0, sizeof tls);
    tls.sock = sock; tls.st = TS_HELLO;
    { u32 i = 0; while (host[i] && i < sizeof tls.host - 1) { tls.host[i] = host[i]; i++; } tls.host[i] = 0; }
    tls_hs_len = 0; tls_rec_have = 0; tls_pt_len = tls_pt_off = 0;
    tls_rand(tls.cr, 32);
    u8 b[512]; u32 o = 0;
    b[o++] = 3; b[o++] = 3; memcpy(b + o, tls.cr, 32); o += 32;
    b[o++] = 0;                                                         /* no session id */
    b[o++] = 0; b[o++] = 4; b[o++] = 0xC0; b[o++] = 0x2B; b[o++] = 0xC0; b[o++] = 0x2F;
    b[o++] = 1; b[o++] = 0;                                             /* null compression */
    u32 extp = o; o += 2;
    if (!tls_is_ip(tls.host)) {
        u32 hl = 0; while (tls.host[hl]) hl++;
        tls_put16(b + o, 0); tls_put16(b + o + 2, hl + 5); tls_put16(b + o + 4, hl + 3); b[o + 6] = 0; tls_put16(b + o + 7, hl);
        memcpy(b + o + 9, tls.host, hl); o += 9 + hl;
    }
    static const u8 ext[] = {
        0x00, 0x0a, 0x00, 0x08, 0x00, 0x06, 0x00, 0x1d, 0x00, 0x17, 0x00, 0x18,         /* supported_groups: x25519, P-256, P-384 */
        0x00, 0x0b, 0x00, 0x02, 0x01, 0x00,                                             /* ec_point_formats: uncompressed */
        0x00, 0x0d, 0x00, 0x0c, 0x00, 0x0a, 0x04, 0x03, 0x05, 0x03, 0x04, 0x01, 0x05, 0x01, 0x06, 0x01,   /* signature_algorithms */
        0x00, 0x17, 0x00, 0x00,                                                         /* extended_master_secret */
        0xff, 0x01, 0x00, 0x01, 0x00 };                                                 /* renegotiation_info */
    memcpy(b + o, ext, sizeof ext); o += sizeof ext;
    tls_put16(b + extp, o - extp - 2);
    sha256_init(&tls.hh);
    return tls_send_hs(1, b, o) == 0 ? 0 : tls_fail("Could not send the TLS hello");
}

static int tls_sigkind(int sa) { return sa == 0x0401 ? 1 : sa == 0x0501 ? 2 : sa == 0x0601 ? 3 : sa == 0x0403 ? 1 : sa == 0x0503 ? 2 : 0; }
static int tls_on_hello(const u8 *b, u32 n) {
    if (tls.got_hello || n < 38) return tls_fail("Bad server hello");
    if (b[0] != 3 || b[1] != 3) return tls_fail("Server does not speak TLS 1.2");
    memcpy(tls.sr, b + 2, 32);
    u32 sl = b[34]; u32 o = 35 + sl;
    if (sl > 32 || o + 3 > n) return tls_fail("Bad server hello");
    tls.suite = b[o] << 8 | b[o + 1];
    if (tls.suite != 0xC02F && tls.suite != 0xC02B) return tls_fail("Server chose a cipher this OS does not have");
    if (b[o + 2] != 0) return tls_fail("Server wants compression");
    o += 3;
    if (o + 2 <= n) {
        u32 el = (u32)b[o] << 8 | b[o + 1]; o += 2;
        if (o + el > n) return tls_fail("Bad server hello");
        while (el >= 4) {
            u32 id = (u32)b[o] << 8 | b[o + 1], l = (u32)b[o + 2] << 8 | b[o + 3];
            if (4 + l > el) return tls_fail("Bad server hello");
            if (id == 0x17) tls.ems = 1;
            o += 4 + l; el -= 4 + l;
        }
    }
    tls.got_hello = 1; return 0;
}
static int tls_on_cert(const u8 *b, u32 n) {
    if (!tls.got_hello || tls.got_cert || n < 3) return tls_fail("Unexpected certificate message");
    u32 tot = (u32)b[0] << 16 | (u32)b[1] << 8 | b[2];
    if (tot + 3 != n) return tls_fail("Bad certificate message");
    int nc = 0; u32 o = 3;
    while (o + 3 <= n) {
        u32 l = (u32)b[o] << 16 | (u32)b[o + 1] << 8 | b[o + 2]; o += 3;
        if (o + l > n) return tls_fail("Bad certificate message");
        if (nc < TLS_MAXCERT) { if (!x509_parse(b + o, l, &tls_cs[nc])) return tls_fail("Could not read the server certificate"); nc++; }
        o += l;
    }
    if (!nc) return tls_fail("Server sent no certificate");
    const struct cert *lf = &tls_cs[0];
    if (tls.suite == 0xC02F && lf->ktype != 1) return tls_fail("Certificate key does not match the cipher");
    if (tls.suite == 0xC02B && lf->ktype < 2) return tls_fail("Certificate key does not match the cipher");
    if (lf->ktype == 1 && (lf->k1l > sizeof tls.kmod || lf->k2l > sizeof tls.kexp)) return tls_fail("Certificate key too large");
    tls.ktype = lf->ktype;
    if (lf->ktype == 1) { memcpy(tls.kmod, lf->k1, lf->k1l); tls.kmodl = lf->k1l; memcpy(tls.kexp, lf->k2, lf->k2l); tls.kexpl = lf->k2l; }
    else { memcpy(tls.kpt, lf->k1, lf->k1l); tls.kmodl = lf->k1l; }
    if (tls_verify) { const char *e = tls_chain_check(nc, tls.host); if (e) return tls_fail(e); tls.secure = 1; }
    tls.got_cert = 1; return 0;
}
static int tls_on_ske(const u8 *b, u32 n) {
    if (!tls.got_cert || tls.got_ske || n < 4) return tls_fail("Unexpected key exchange message");
    int grp = b[1] << 8 | b[2]; u32 pl = b[3];
    if (b[0] != 3 || !((grp == 0x1d && pl == 32) || (grp == 0x17 && pl == 65 && b[4] == 4) || (grp == 0x18 && pl == 97 && b[4] == 4)))
        return tls_fail("Server key exchange uses a curve this OS does not have");
    if (n < 4 + pl + 4) return tls_fail("Bad key exchange message");
    tls.group = grp; tls.publen = (int)pl;
    if (grp == 0x1d) memcpy(tls.spub, b + 4, 32); else memcpy(tls.spub, b + 5, pl - 1);
    u32 o = 4 + pl, plen = o;
    int sa = b[o] << 8 | b[o + 1]; u32 sl = (u32)b[o + 2] << 8 | b[o + 3]; o += 4;
    if (o + sl != n) return tls_fail("Bad key exchange message");
    int kind = tls_sigkind(sa);
    if (!kind) return tls_fail("Server signed with an algorithm this OS does not have");
    u8 sd[64 + 4 + 97], h[64]; memcpy(sd, tls.cr, 32); memcpy(sd + 32, tls.sr, 32); memcpy(sd + 64, b, plen);
    int hl = tc_hash(kind, sd, 64 + plen, h), ok = 0;
    if ((sa & 0xff) == 1 && tls.ktype == 1) ok = rsa_verify(tls.kmod, tls.kmodl, tls.kexp, tls.kexpl, kind, h, b + o, sl);
    else if ((sa & 0xff) == 3 && tls.ktype >= 2) {
        const u8 *s = b + o; struct tlv seq, r, ss;
        if (asn_get(&s, b + o + sl, &seq) && seq.tag == 0x30) {
            const u8 *q = seq.v;
            if (asn_get(&q, seq.v + seq.l, &r) && r.tag == 2 && asn_get(&q, seq.v + seq.l, &ss) && ss.tag == 2)
                ok = ecdsa_verify(tls.ktype, tls.kpt, tls.kmodl, h, (u32)hl, r.v, r.l, ss.v, ss.l);
        }
    }
    if (!ok) return tls_fail("Server key exchange signature is wrong");
    tls.got_ske = 1; return 0;
}
static int tls_on_done(void) {
    if (!tls.got_ske || tls.got_done) return tls_fail("Unexpected server hello done");
    tls.got_done = 1;
    u8 pub[97], pms[48], nz = 0; u32 pubn, pmsn;
    if (tls.group == 0x1d) {
        tls_rand(tls.priv, 32); pubn = 32; pmsn = 32;
        x25519_base(pub, tls.priv); x25519(pms, tls.priv, tls.spub);
    } else {
        int cv = tls.group == 0x17 ? 2 : 3; pmsn = cv == 2 ? 32 : 48;
        tls_rand(tls.priv, pmsn); tls.priv[0] &= 0x7f;                    /* below the group order */
        pub[0] = 4; pubn = 1 + 2 * pmsn;
        if (!ecdh_pub(cv, tls.priv, pub + 1) || !ecdh_shared(cv, tls.priv, tls.spub, pms)) return tls_fail("Server sent a bad key");
    }
    for (u32 i = 0; i < pmsn; i++) nz |= pms[i];
    if (!nz) return tls_fail("Server sent a bad key");
    u8 cke[98]; cke[0] = (u8)pubn; memcpy(cke + 1, pub, pubn);
    if (tls_send_hs(16, cke, pubn + 1) < 0) return tls_fail("Could not send the key exchange");
    u8 seed[64];
    if (tls.ems) {
        struct sha256 c = tls.hh; sha256_fin(&c, seed);
        tls_prf(pms, pmsn, "extended master secret", seed, 32, tls.ms, 48);
    } else {
        memcpy(seed, tls.cr, 32); memcpy(seed + 32, tls.sr, 32);
        tls_prf(pms, pmsn, "master secret", seed, 64, tls.ms, 48);
    }
    memcpy(seed, tls.sr, 32); memcpy(seed + 32, tls.cr, 32);
    u8 kb[40]; tls_prf(tls.ms, 48, "key expansion", seed, 64, kb, 40);
    gcm_setkey(&tls.cg, kb); gcm_setkey(&tls.sg, kb + 16); memcpy(tls.civ, kb + 32, 4); memcpy(tls.siv, kb + 36, 4);
    memset(pms, 0, sizeof pms); memset(kb, 0, 40); memset(tls.priv, 0, sizeof tls.priv);
    u8 ccs = 1;
    if (tls_send_rec(20, &ccs, 1) < 0) return tls_fail("Could not send the key change");
    tls.cenc = 1; tls.cseq = 0;
    u8 hash[32], fin[12];
    { struct sha256 c = tls.hh; sha256_fin(&c, hash); }
    tls_prf(tls.ms, 48, "client finished", hash, 32, fin, 12);
    if (tls_send_hs(20, fin, 12) < 0) return tls_fail("Could not send the finished message");
    tls.st = TS_FIN; return 0;
}
static int tls_on_finished(const u8 *b, u32 n) {
    u8 hash[32], fin[12], d = 0;
    { struct sha256 c = tls.hh; sha256_fin(&c, hash); }
    tls_prf(tls.ms, 48, "server finished", hash, 32, fin, 12);
    if (n != 12) return tls_fail("Bad finished message");
    for (int i = 0; i < 12; i++) d |= (u8)(fin[i] ^ b[i]);
    if (d) return tls_fail("The server's handshake check failed");
    tls.st = TS_OPEN; return 0;
}
static int tls_hs_run(void) {                        /* process every complete handshake message in tls_hs */
    for (;;) {
        if (tls_hs_len < 4) return 0;
        u32 n = (u32)tls_hs[1] << 16 | (u32)tls_hs[2] << 8 | tls_hs[3];
        if (n + 4 > TLS_HS_MAX) return tls_fail("Server message too large");
        if (tls_hs_len < n + 4) return 0;
        int type = tls_hs[0], r = 0;
        if (tls.st == TS_FIN) {
            if (type != 20 || !tls.ccs_in) r = tls_fail("Unexpected message from the server");
            else r = tls_on_finished(tls_hs + 4, n);
        } else if (tls.st == TS_HELLO) {
            switch (type) {
            case 2: tls_hs_add(tls_hs, n + 4); r = tls_on_hello(tls_hs + 4, n); break;
            case 11: tls_hs_add(tls_hs, n + 4); r = tls_on_cert(tls_hs + 4, n); break;
            case 12: tls_hs_add(tls_hs, n + 4); r = tls_on_ske(tls_hs + 4, n); break;
            case 13: r = tls_fail("The server asks for a client certificate"); break;
            case 14: tls_hs_add(tls_hs, n + 4); r = n == 0 ? tls_on_done() : tls_fail("Bad hello done"); break;
            default: r = tls_fail("Unexpected message from the server"); break;
            }
        }
        if (r < 0) return -1;
        tls_hs_len -= n + 4; memmove(tls_hs, tls_hs + n + 4, tls_hs_len);
        if (tls.st == TS_OPEN) { tls_hs_len = 0; return 0; }
    }
}
/* one record from the wire: 1 = handled, 0 = need more bytes, -1 = error */
static int tls_get_record(void) {
    if (tls.st == TS_ERR) return -1;
    if (tls_rec_have < 5) {
        int n = tcp_read(tls.sock, tls_rec + tls_rec_have, (int)(5 - tls_rec_have));
        if (n > 0) tls_rec_have += (u32)n;
        if (tls_rec_have < 5) return 0;
    }
    u32 len = (u32)tls_rec[3] << 8 | tls_rec[4];
    if (tls_rec[1] != 3 || len > TLS_REC_MAX) return tls_fail("Not a TLS server (bad record)");
    if (tls_rec_have < 5 + len) {
        int n = tcp_read(tls.sock, tls_rec + tls_rec_have, (int)(5 + len - tls_rec_have));
        if (n > 0) tls_rec_have += (u32)n;
        if (tls_rec_have < 5 + len) return 0;
    }
    int type = tls_rec[0]; const u8 *body = tls_rec + 5; u32 pl = len;
    tls_rec_have = 0;
    if (tls.sdec) {
        if (len < 24) return tls_fail("Bad encrypted record");
        pl = len - 24;
        u8 nonce[12], aad[13];
        memcpy(nonce, tls.siv, 4); memcpy(nonce + 4, body, 8);
        tc_wr64(aad, tls.sseq); aad[8] = (u8)type; aad[9] = 3; aad[10] = 3; tls_put16(aad + 11, pl);
        if (gcm_open(&tls.sg, nonce, aad, 13, body + 8, pl, tls_pt, body + 8 + pl) < 0) return tls_fail("Corrupted data from the server (bad MAC)");
        tls.sseq++;
    } else { memcpy(tls_pt, body, len); }
    tls_pt_off = 0; tls_pt_len = 0;
    switch (type) {
    case 20:
        if (tls.st != TS_FIN || tls.ccs_in || pl != 1 || tls_pt[0] != 1) return tls_fail("Unexpected key change from the server");
        tls.ccs_in = 1; tls.sdec = 1; tls.sseq = 0; return 1;
    case 21:
        if (pl >= 2 && tls_pt[1] == 0) { if (tls.st == TS_OPEN) tls.st = TS_CLOSED; else return tls_fail("The server closed the connection during the handshake"); return 1; }
        if (pl >= 2 && tls_pt[0] == 1 && tls_pt[1] == 100) return 1;                         /* no_renegotiation warning */
        return tls_fail(pl >= 2 ? tls_alert_text(tls_pt[1]) : "TLS alert from the server");
    case 22:
        if (tls.st == TS_OPEN) return 1;                                                      /* HelloRequest / tickets: ignore */
        if (tls_hs_len + pl > TLS_HS_MAX) return tls_fail("Server message too large");
        memcpy(tls_hs + tls_hs_len, tls_pt, pl); tls_hs_len += pl;
        return tls_hs_run() < 0 ? -1 : 1;
    case 23:
        if (tls.st != TS_OPEN) return tls_fail("Data before the handshake finished");
        tls_pt_len = pl; return 1;
    }
    return tls_fail("Unknown TLS record");
}
/* drives the handshake: 1 = connection open, 0 = still working, -1 = failed (tls_err()) */
static int tls_step(void) {
    for (int guard = 0; guard < 64 && tls.st != TS_OPEN && tls.st != TS_ERR && tls.st != TS_CLOSED; guard++) { if (tls_get_record() <= 0) break; }
    if (tls.st == TS_ERR) return -1;
    return tls.st == TS_OPEN || tls.st == TS_CLOSED;
}
static int tls_write(const u8 *d, int n) {            /* returns bytes taken (may be less than n), 0 = try again later, -1 = error */
    if (tls.st != TS_OPEN) return -1;
    if (n > 1400) n = 1400;
    return tls_send_rec(23, d, (u32)n) == 0 ? n : 0;
}
static int tls_read(u8 *buf, int max) {               /* bytes of plain data, 0 = nothing right now */
    for (int guard = 0; guard < 8 && tls_pt_off >= tls_pt_len && (tls.st == TS_OPEN); guard++) { if (tls_get_record() <= 0) break; }
    if (tls_pt_off >= tls_pt_len) return 0;
    u32 n = tls_pt_len - tls_pt_off; if (n > (u32)max) n = (u32)max;
    memcpy(buf, tls_pt + tls_pt_off, n); tls_pt_off += n;
    return (int)n;
}
static int tls_failed(void) { return tls.st == TS_ERR; }
static int tls_eof(void) {
    if (tls_pt_off < tls_pt_len) return 0;
    return tls.st == TS_CLOSED || (tls.st == TS_OPEN && tcp_eof(tls.sock));
}
static void tls_close(void) {
    if (tls.st == TS_OPEN) { u8 a[2] = { 1, 0 }; tls_send_rec(21, a, 2); }
    if (tls.st != TS_ERR) tls.st = TS_CLOSED;
}
#endif

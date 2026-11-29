/* tlscrypto.h - the crypto behind tls.h (included by net.h): SHA-256/384/512, HMAC, AES-128-GCM,
 * X25519, big numbers (Montgomery), RSA PKCS#1 v1.5 verification and ECDSA P-256/P-384 verification.
 * Plain C, no libgcc needed (no 64-bit division), no dynamic memory.
 * Needs: u8 u16 u32 i32 u64 i64, memcpy/memset/memcmp.
 */
#ifndef TLSCRYPTO_H
#define TLSCRYPTO_H
#include "tlsconst.h"

static u32 tc_ror(u32 x, int n) { return (x >> n) | (x << (32 - n)); }
static u64 tc_ror64(u64 x, int n) { return (x >> n) | (x << (64 - n)); }
static u32 tc_rd32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }
static void tc_wr32(u8 *p, u32 v) { p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v; }
static void tc_wr64(u8 *p, u64 v) { tc_wr32(p, (u32)(v >> 32)); tc_wr32(p + 4, (u32)v); }

/* ---------------------------------------------------------------- SHA-256 */
struct sha256 { u32 h[8]; u8 buf[64]; u32 n; u64 total; };
static void sha256_block(u32 *h, const u8 *p) {
    u32 w[64], a, b, c, d, e, f, g, hh;
    for (int i = 0; i < 16; i++) w[i] = tc_rd32(p + 4 * i);
    for (int i = 16; i < 64; i++) {
        u32 s0 = tc_ror(w[i - 15], 7) ^ tc_ror(w[i - 15], 18) ^ (w[i - 15] >> 3);
        u32 s1 = tc_ror(w[i - 2], 17) ^ tc_ror(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = h[0]; b = h[1]; c = h[2]; d = h[3]; e = h[4]; f = h[5]; g = h[6]; hh = h[7];
    for (int i = 0; i < 64; i++) {
        u32 S1 = tc_ror(e, 6) ^ tc_ror(e, 11) ^ tc_ror(e, 25), ch = (e & f) ^ (~e & g);
        u32 t1 = hh + S1 + ch + sha256_k[i] + w[i];
        u32 S0 = tc_ror(a, 2) ^ tc_ror(a, 13) ^ tc_ror(a, 22), mj = (a & b) ^ (a & c) ^ (b & c);
        u32 t2 = S0 + mj;
        hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}
static void sha256_init(struct sha256 *c) { for (int i = 0; i < 8; i++) c->h[i] = sha256_h0[i]; c->n = 0; c->total = 0; }
static void sha256_upd(struct sha256 *c, const u8 *d, u32 n) {
    c->total += n;
    while (n) {
        u32 t = 64 - c->n; if (t > n) t = n;
        memcpy(c->buf + c->n, d, t); c->n += t; d += t; n -= t;
        if (c->n == 64) { sha256_block(c->h, c->buf); c->n = 0; }
    }
}
static void sha256_fin(struct sha256 *c, u8 *out) {       /* destroys the context */
    u64 bits = c->total * 8; u8 pad = 0x80, z = 0;
    sha256_upd(c, &pad, 1);
    while (c->n != 56) sha256_upd(c, &z, 1);
    u8 l[8]; tc_wr64(l, bits); sha256_upd(c, l, 8);
    for (int i = 0; i < 8; i++) tc_wr32(out + 4 * i, c->h[i]);
}
static void sha256(const u8 *d, u32 n, u8 *out) { struct sha256 c; sha256_init(&c); sha256_upd(&c, d, n); sha256_fin(&c, out); }

/* ------------------------------------------------------- SHA-384 / SHA-512 */
struct sha512 { u64 h[8]; u8 buf[128]; u32 n; u64 total; };
static void sha512_block(u64 *h, const u8 *p) {
    u64 w[80], a, b, c, d, e, f, g, hh;
    for (int i = 0; i < 16; i++) w[i] = (u64)tc_rd32(p + 8 * i) << 32 | tc_rd32(p + 8 * i + 4);
    for (int i = 16; i < 80; i++) {
        u64 s0 = tc_ror64(w[i - 15], 1) ^ tc_ror64(w[i - 15], 8) ^ (w[i - 15] >> 7);
        u64 s1 = tc_ror64(w[i - 2], 19) ^ tc_ror64(w[i - 2], 61) ^ (w[i - 2] >> 6);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = h[0]; b = h[1]; c = h[2]; d = h[3]; e = h[4]; f = h[5]; g = h[6]; hh = h[7];
    for (int i = 0; i < 80; i++) {
        u64 S1 = tc_ror64(e, 14) ^ tc_ror64(e, 18) ^ tc_ror64(e, 41), ch = (e & f) ^ (~e & g);
        u64 t1 = hh + S1 + ch + sha512_k[i] + w[i];
        u64 S0 = tc_ror64(a, 28) ^ tc_ror64(a, 34) ^ tc_ror64(a, 39), mj = (a & b) ^ (a & c) ^ (b & c);
        u64 t2 = S0 + mj;
        hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}
static void sha512_init(struct sha512 *c, int is384) {
    for (int i = 0; i < 8; i++) c->h[i] = is384 ? sha384_h0[i] : sha512_h0[i];
    c->n = 0; c->total = 0;
}
static void sha512_upd(struct sha512 *c, const u8 *d, u32 n) {
    c->total += n;
    while (n) {
        u32 t = 128 - c->n; if (t > n) t = n;
        memcpy(c->buf + c->n, d, t); c->n += t; d += t; n -= t;
        if (c->n == 128) { sha512_block(c->h, c->buf); c->n = 0; }
    }
}
static void sha512_fin(struct sha512 *c, u8 *out, int outlen) {
    u64 bits = c->total * 8; u8 pad = 0x80, z = 0;
    sha512_upd(c, &pad, 1);
    while (c->n != 112) sha512_upd(c, &z, 1);
    u8 l[16] = { 0 }; tc_wr64(l + 8, bits); sha512_upd(c, l, 16);
    for (int i = 0; i < outlen / 8; i++) tc_wr64(out + 8 * i, c->h[i]);
}
/* hash of the given kind: 1 = SHA-256, 2 = SHA-384, 3 = SHA-512; returns the digest length */
static int tc_hash(int kind, const u8 *d, u32 n, u8 *out) {
    if (kind == 1) { sha256(d, n, out); return 32; }
    struct sha512 c; sha512_init(&c, kind == 2); sha512_upd(&c, d, n);
    int l = kind == 2 ? 48 : 64; sha512_fin(&c, out, l); return l;
}

/* ------------------------------------------------------------ HMAC-SHA256 */
struct hmac256 { struct sha256 in, out; };
static void hmac256_init(struct hmac256 *h, const u8 *key, u32 kl) {
    u8 k[64] = { 0 }, p[64];
    if (kl > 64) sha256(key, kl, k); else memcpy(k, key, kl);
    for (int i = 0; i < 64; i++) p[i] = k[i] ^ 0x36;
    sha256_init(&h->in); sha256_upd(&h->in, p, 64);
    for (int i = 0; i < 64; i++) p[i] = k[i] ^ 0x5c;
    sha256_init(&h->out); sha256_upd(&h->out, p, 64);
}
static void hmac256_fin(struct hmac256 *h, u8 *mac) {
    u8 t[32]; sha256_fin(&h->in, t);
    sha256_upd(&h->out, t, 32); sha256_fin(&h->out, mac);
}
/* TLS 1.2 PRF (P_SHA256): out = PRF(secret, label, seed) */
static void tls_prf(const u8 *sec, u32 sl, const char *label, const u8 *seed, u32 seedl, u8 *out, u32 outl) {
    u32 ll = 0; while (label[ll]) ll++;
    u8 a[32], t[32]; struct hmac256 h;
    hmac256_init(&h, sec, sl); sha256_upd(&h.in, (const u8 *)label, ll); sha256_upd(&h.in, seed, seedl); hmac256_fin(&h, a);
    for (u32 o = 0; o < outl;) {
        hmac256_init(&h, sec, sl); sha256_upd(&h.in, a, 32); sha256_upd(&h.in, (const u8 *)label, ll); sha256_upd(&h.in, seed, seedl); hmac256_fin(&h, t);
        for (u32 i = 0; i < 32 && o < outl; i++) out[o++] = t[i];
        hmac256_init(&h, sec, sl); sha256_upd(&h.in, a, 32); hmac256_fin(&h, a);
    }
}

/* ---------------------------------------------------------------- AES-128 */
static u8 aes_sb[256]; static int aes_ready;
static void aes_make_sbox(void) {
    u8 p = 1, q = 1;
    do {
        p = (u8)(p ^ (p << 1) ^ ((p & 0x80) ? 0x1B : 0));
        q ^= (u8)(q << 1); q ^= (u8)(q << 2); q ^= (u8)(q << 4); if (q & 0x80) q ^= 0x09;
        u8 x = (u8)(q ^ (u8)((q << 1) | (q >> 7)) ^ (u8)((q << 2) | (q >> 6)) ^ (u8)((q << 3) | (q >> 5)) ^ (u8)((q << 4) | (q >> 4)));
        aes_sb[p] = (u8)(x ^ 0x63);
    } while (p != 1);
    aes_sb[0] = 0x63; aes_ready = 1;
}
static u8 aes_xt(u8 x) { return (u8)((x << 1) ^ ((x & 0x80) ? 0x1B : 0)); }
static void aes_key(u8 *rk, const u8 *key) {          /* rk: 176 bytes */
    if (!aes_ready) aes_make_sbox();
    memcpy(rk, key, 16);
    u8 rc = 1;
    for (int i = 16; i < 176; i += 4) {
        u8 t[4]; memcpy(t, rk + i - 4, 4);
        if ((i & 15) == 0) {
            u8 x = t[0]; t[0] = (u8)(aes_sb[t[1]] ^ rc); t[1] = aes_sb[t[2]]; t[2] = aes_sb[t[3]]; t[3] = aes_sb[x];
            rc = aes_xt(rc);
        }
        for (int k = 0; k < 4; k++) rk[i + k] = (u8)(rk[i - 16 + k] ^ t[k]);
    }
}
static void aes_enc(const u8 *rk, const u8 *in, u8 *out) {
    u8 s[16], t[16];
    for (int i = 0; i < 16; i++) s[i] = (u8)(in[i] ^ rk[i]);
    for (int rd = 1; rd <= 10; rd++) {
        for (int i = 0; i < 16; i++) t[i] = aes_sb[s[i]];
        for (int c = 0; c < 4; c++) for (int r = 0; r < 4; r++) s[r + 4 * c] = t[r + 4 * ((c + r) & 3)];
        if (rd < 10) for (int c = 0; c < 4; c++) {
            u8 *p = s + 4 * c, a0 = p[0], a1 = p[1], a2 = p[2], a3 = p[3], x = (u8)(a0 ^ a1 ^ a2 ^ a3);
            p[0] = (u8)(a0 ^ x ^ aes_xt((u8)(a0 ^ a1))); p[1] = (u8)(a1 ^ x ^ aes_xt((u8)(a1 ^ a2)));
            p[2] = (u8)(a2 ^ x ^ aes_xt((u8)(a2 ^ a3))); p[3] = (u8)(a3 ^ x ^ aes_xt((u8)(a3 ^ a0)));
        }
        for (int i = 0; i < 16; i++) s[i] ^= rk[16 * rd + i];
    }
    memcpy(out, s, 16);
}

/* ---------------------------------------------------------------- AES-GCM */
struct gcm { u8 rk[176]; u32 h[4]; };
static void gcm_setkey(struct gcm *g, const u8 *key) {
    u8 z[16] = { 0 }, hb[16];
    aes_key(g->rk, key); aes_enc(g->rk, z, hb);
    for (int i = 0; i < 4; i++) g->h[i] = tc_rd32(hb + 4 * i);
}
static void gf_mul(u32 *x, const u32 *h) {
    u32 z[4] = { 0, 0, 0, 0 }, v[4] = { h[0], h[1], h[2], h[3] };
    for (int i = 0; i < 128; i++) {
        if ((x[i >> 5] >> (31 - (i & 31))) & 1) { z[0] ^= v[0]; z[1] ^= v[1]; z[2] ^= v[2]; z[3] ^= v[3]; }
        u32 lsb = v[3] & 1;
        v[3] = (v[3] >> 1) | (v[2] << 31); v[2] = (v[2] >> 1) | (v[1] << 31); v[1] = (v[1] >> 1) | (v[0] << 31); v[0] >>= 1;
        if (lsb) v[0] ^= 0xE1000000u;
    }
    x[0] = z[0]; x[1] = z[1]; x[2] = z[2]; x[3] = z[3];
}
static void ghash_upd(u32 *y, const u32 *h, const u8 *d, u32 n) {
    while (n) {
        u8 b[16] = { 0 }; u32 t = n < 16 ? n : 16; memcpy(b, d, t);
        for (int i = 0; i < 4; i++) y[i] ^= tc_rd32(b + 4 * i);
        gf_mul(y, h); d += t; n -= t;
    }
}
static void gcm_ctr(const struct gcm *g, const u8 *iv12, const u8 *in, u32 n, u8 *out) {
    u8 cb[16], ks[16]; u32 ctr = 2;
    memcpy(cb, iv12, 12);
    for (u32 o = 0; o < n; o += 16) {
        tc_wr32(cb + 12, ctr++); aes_enc(g->rk, cb, ks);
        u32 t = n - o < 16 ? n - o : 16;
        for (u32 i = 0; i < t; i++) out[o + i] = (u8)(in[o + i] ^ ks[i]);
    }
}
static void gcm_tag(const struct gcm *g, const u8 *iv12, const u8 *aad, u32 al, const u8 *ct, u32 n, u8 *tag) {
    u32 y[4] = { 0, 0, 0, 0 }; u8 lb[16], j0[16], ek[16];
    ghash_upd(y, g->h, aad, al); ghash_upd(y, g->h, ct, n);
    tc_wr64(lb, (u64)al * 8); tc_wr64(lb + 8, (u64)n * 8); ghash_upd(y, g->h, lb, 16);
    memcpy(j0, iv12, 12); tc_wr32(j0 + 12, 1); aes_enc(g->rk, j0, ek);
    for (int i = 0; i < 4; i++) tc_wr32(tag + 4 * i, y[i]);
    for (int i = 0; i < 16; i++) tag[i] ^= ek[i];
}
static void gcm_seal(const struct gcm *g, const u8 *iv12, const u8 *aad, u32 al, const u8 *in, u32 n, u8 *out, u8 *tag) {
    gcm_ctr(g, iv12, in, n, out); gcm_tag(g, iv12, aad, al, out, n, tag);
}
static int gcm_open(const struct gcm *g, const u8 *iv12, const u8 *aad, u32 al, const u8 *in, u32 n, u8 *out, const u8 *tag) {
    u8 t[16], d = 0; gcm_tag(g, iv12, aad, al, in, n, t);
    for (int i = 0; i < 16; i++) d |= (u8)(t[i] ^ tag[i]);
    if (d) return -1;
    gcm_ctr(g, iv12, in, n, out); return 0;
}

/* ----------------------------------------------------------------- X25519 */
typedef i64 gf25[16];
static void x_car(gf25 o) {
    i64 c;
    for (int i = 0; i < 16; i++) {
        o[i] += (1LL << 16); c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c * 65536;
    }
}
static void x_sel(gf25 p, gf25 q, int b) {
    i64 c = ~((i64)b - 1);
    for (int i = 0; i < 16; i++) { i64 t = c & (p[i] ^ q[i]); p[i] ^= t; q[i] ^= t; }
}
static void x_pack(u8 *o, const gf25 n) {
    gf25 m, t; int b;
    for (int i = 0; i < 16; i++) t[i] = n[i];
    x_car(t); x_car(t); x_car(t);
    for (int j = 0; j < 2; j++) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; i++) { m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1); m[i - 1] &= 0xffff; }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        b = (int)((m[15] >> 16) & 1); m[14] &= 0xffff;
        x_sel(t, m, 1 - b);
    }
    for (int i = 0; i < 16; i++) { o[2 * i] = (u8)(t[i] & 0xff); o[2 * i + 1] = (u8)(t[i] >> 8); }
}
static void x_unpack(gf25 o, const u8 *n) { for (int i = 0; i < 16; i++) o[i] = n[2 * i] + ((i64)n[2 * i + 1] << 8); o[15] &= 0x7fff; }
static void x_add(gf25 o, const gf25 a, const gf25 b) { for (int i = 0; i < 16; i++) o[i] = a[i] + b[i]; }
static void x_sub(gf25 o, const gf25 a, const gf25 b) { for (int i = 0; i < 16; i++) o[i] = a[i] - b[i]; }
static void x_mul(gf25 o, const gf25 a, const gf25 b) {
    i64 t[31];
    for (int i = 0; i < 31; i++) t[i] = 0;
    for (int i = 0; i < 16; i++) for (int j = 0; j < 16; j++) t[i + j] += a[i] * b[j];
    for (int i = 0; i < 15; i++) t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; i++) o[i] = t[i];
    x_car(o); x_car(o);
}
static void x_inv(gf25 o, const gf25 in) {
    gf25 c;
    for (int i = 0; i < 16; i++) c[i] = in[i];
    for (int a = 253; a >= 0; a--) { x_mul(c, c, c); if (a != 2 && a != 4) x_mul(c, c, in); }
    for (int i = 0; i < 16; i++) o[i] = c[i];
}
/* q = n * p  (32-byte little-endian scalar and u-coordinate) */
static void x25519(u8 *q, const u8 *n, const u8 *p) {
    static const gf25 c121665 = { 0xDB41, 1 };
    u8 z[32]; i64 x[80]; gf25 a, b, c, d, e, f;
    for (int i = 0; i < 31; i++) z[i] = n[i];
    z[31] = (u8)((n[31] & 127) | 64); z[0] &= 248;
    x_unpack(x, p);
    for (int i = 0; i < 16; i++) { b[i] = x[i]; d[i] = a[i] = c[i] = 0; }
    a[0] = d[0] = 1;
    for (int i = 254; i >= 0; --i) {
        int r = (z[i >> 3] >> (i & 7)) & 1;
        x_sel(a, b, r); x_sel(c, d, r);
        x_add(e, a, c); x_sub(a, a, c); x_add(c, b, d); x_sub(b, b, d);
        x_mul(d, e, e); x_mul(f, a, a); x_mul(a, c, a); x_mul(c, b, e);
        x_add(e, a, c); x_sub(a, a, c); x_mul(b, a, a); x_sub(c, d, f);
        x_mul(a, c, c121665); x_add(a, a, d); x_mul(c, c, a); x_mul(a, d, f);
        x_mul(d, b, x); x_mul(b, e, e);
        x_sel(a, b, r); x_sel(c, d, r);
    }
    for (int i = 0; i < 16; i++) { x[i + 16] = a[i]; x[i + 32] = c[i]; x[i + 48] = b[i]; x[i + 64] = d[i]; }
    x_inv(x + 32, x + 32); x_mul(x + 16, x + 16, x + 32);
    x_pack(q, x + 16);
}
static void x25519_base(u8 *q, const u8 *n) { u8 g[32] = { 9 }; x25519(q, n, g); }

/* ------------------------------------------------- big numbers (Montgomery) */
#define MP_W 128                                  /* up to 4096-bit moduli */
struct mpm { int len; u32 n0; u32 n[MP_W], rr[MP_W]; };
static void mp_load(u32 *a, int words, const u8 *p, u32 n) {      /* big-endian bytes -> little-endian words */
    for (int i = 0; i < words; i++) a[i] = 0;
    for (u32 i = 0; i < n; i++) { u32 bi = n - 1 - i; if ((bi >> 2) < (u32)words) a[bi >> 2] |= (u32)p[i] << (8 * (bi & 3)); }
}
static void mp_store(u8 *p, u32 n, const u32 *a, int words) {
    for (u32 i = 0; i < n; i++) { u32 bi = n - 1 - i; p[i] = (bi >> 2 < (u32)words) ? (u8)(a[bi >> 2] >> (8 * (bi & 3))) : 0; }
}
static int mp_cmp(const u32 *a, const u32 *b, int len) {
    for (int i = len - 1; i >= 0; i--) if (a[i] != b[i]) return a[i] > b[i] ? 1 : -1;
    return 0;
}
static u32 mp_sub(u32 *r, const u32 *a, const u32 *b, int len) {
    u64 br = 0;
    for (int i = 0; i < len; i++) { u64 d = (u64)a[i] - b[i] - br; r[i] = (u32)d; br = (d >> 32) & 1; }
    return (u32)br;
}
static u32 mp_add(u32 *r, const u32 *a, const u32 *b, int len) {
    u64 c = 0;
    for (int i = 0; i < len; i++) { c += (u64)a[i] + b[i]; r[i] = (u32)c; c >>= 32; }
    return (u32)c;
}
static int mp_iszero(const u32 *a, int len) { u32 x = 0; for (int i = 0; i < len; i++) x |= a[i]; return x == 0; }
static int mpm_init(struct mpm *m, const u8 *nbytes, u32 nl) {     /* modulus as big-endian bytes; 0 = unusable */
    while (nl && !*nbytes) { nbytes++; nl--; }
    if (!nl || nl > MP_W * 4 || !(nbytes[nl - 1] & 1)) return 0;
    m->len = (int)((nl + 3) / 4);
    mp_load(m->n, m->len, nbytes, nl);
    u32 x = m->n[0];                                   /* Newton: x = n^-1 mod 2^32 */
    for (int i = 0; i < 5; i++) x *= 2 - m->n[0] * x;
    m->n0 = (u32)(0 - x);
    /* rr = R^2 mod n by doubling 1 for 2*32*len steps */
    u32 t[MP_W]; for (int i = 0; i < m->len; i++) t[i] = 0;
    t[0] = 1;
    if (m->len == 1 && m->n[0] == 1) return 0;
    for (int k = 0; k < 64 * m->len; k++) {
        u32 c = 0;
        for (int i = 0; i < m->len; i++) { u32 nc = t[i] >> 31; t[i] = (t[i] << 1) | c; c = nc; }
        if (c || mp_cmp(t, m->n, m->len) >= 0) mp_sub(t, t, m->n, m->len);
    }
    for (int i = 0; i < m->len; i++) m->rr[i] = t[i];
    return 1;
}
static void mpm_mul(const struct mpm *m, u32 *r, const u32 *a, const u32 *b) {
    u32 t[MP_W + 2]; int L = m->len;
    for (int i = 0; i < L + 2; i++) t[i] = 0;
    for (int i = 0; i < L; i++) {
        u64 c = 0;
        for (int j = 0; j < L; j++) { c += (u64)a[j] * b[i] + t[j]; t[j] = (u32)c; c >>= 32; }
        c += t[L]; t[L] = (u32)c; t[L + 1] = (u32)(c >> 32);
        u32 mq = t[0] * m->n0;
        c = ((u64)mq * m->n[0] + t[0]) >> 32;
        for (int j = 1; j < L; j++) { c += (u64)mq * m->n[j] + t[j]; t[j - 1] = (u32)c; c >>= 32; }
        c += t[L]; t[L - 1] = (u32)c; t[L] = t[L + 1] + (u32)(c >> 32);
    }
    if (t[L] || mp_cmp(t, m->n, L) >= 0) mp_sub(t, t, m->n, L);
    for (int i = 0; i < L; i++) r[i] = t[i];
}
static void mpm_to(const struct mpm *m, u32 *r, const u32 *a) { mpm_mul(m, r, a, m->rr); }
static void mpm_from(const struct mpm *m, u32 *r, const u32 *a) {
    u32 one[MP_W]; for (int i = 0; i < m->len; i++) one[i] = 0; one[0] = 1;
    mpm_mul(m, r, a, one);
}
static void mpm_addm(const struct mpm *m, u32 *r, const u32 *a, const u32 *b) {
    u32 c = mp_add(r, a, b, m->len);
    if (c || mp_cmp(r, m->n, m->len) >= 0) mp_sub(r, r, m->n, m->len);
}
static void mpm_subm(const struct mpm *m, u32 *r, const u32 *a, const u32 *b) {
    if (mp_sub(r, a, b, m->len)) mp_add(r, r, m->n, m->len);
}
/* r = base^e (base and r in Montgomery form, e a plain little-endian number of ebits bits) */
static void mpm_exp(const struct mpm *m, u32 *r, const u32 *base, const u32 *e, int ebits) {
    u32 acc[MP_W], one[MP_W];
    for (int i = 0; i < m->len; i++) one[i] = 0;
    one[0] = 1; mpm_to(m, acc, one);
    for (int i = ebits - 1; i >= 0; i--) {
        mpm_mul(m, acc, acc, acc);
        if ((e[i >> 5] >> (i & 31)) & 1) mpm_mul(m, acc, acc, base);
    }
    for (int i = 0; i < m->len; i++) r[i] = acc[i];
}

/* ------------------------------------------------------------ RSA verify */
static struct mpm tc_mp;
static const u8 tc_di256[19] = { 0x30,0x31,0x30,0x0d,0x06,0x09,0x60,0x86,0x48,0x01,0x65,0x03,0x04,0x02,0x01,0x05,0x00,0x04,0x20 };
static const u8 tc_di384[19] = { 0x30,0x41,0x30,0x0d,0x06,0x09,0x60,0x86,0x48,0x01,0x65,0x03,0x04,0x02,0x02,0x05,0x00,0x04,0x30 };
static const u8 tc_di512[19] = { 0x30,0x51,0x30,0x0d,0x06,0x09,0x60,0x86,0x48,0x01,0x65,0x03,0x04,0x02,0x03,0x05,0x00,0x04,0x40 };
/* PKCS#1 v1.5 signature over `hash` (kind 1/2/3 = SHA-256/384/512) */
static int rsa_verify(const u8 *mod, u32 ml, const u8 *ex, u32 el, int kind, const u8 *hash, const u8 *sig, u32 sl) {
    while (ml && !*mod) { mod++; ml--; }
    while (el && !*ex) { ex++; el--; }
    if (ml < 128 || el == 0 || el > 4 || sl != ml) return 0;
    if (!mpm_init(&tc_mp, mod, ml)) return 0;
    u32 s[MP_W], sm[MP_W], r[MP_W], e = 0, ev[1];
    int L = tc_mp.len;
    for (u32 i = 0; i < el; i++) e = e << 8 | ex[i];
    if (e < 3 || !(e & 1)) return 0;
    mp_load(s, L, sig, sl);
    if (mp_cmp(s, tc_mp.n, L) >= 0) return 0;
    ev[0] = e;
    int eb = 32; while (eb > 1 && !((e >> (eb - 1)) & 1)) eb--;
    mpm_to(&tc_mp, sm, s); mpm_exp(&tc_mp, r, sm, ev, eb); mpm_from(&tc_mp, r, r);
    u8 em[512]; mp_store(em, ml, r, L);
    const u8 *di = kind == 1 ? tc_di256 : kind == 2 ? tc_di384 : tc_di512;
    u32 hl = kind == 1 ? 32 : kind == 2 ? 48 : 64, tl = 19 + hl;
    if (ml < tl + 11) return 0;
    u32 pad = ml - tl - 3;
    if (em[0] != 0 || em[1] != 1 || em[2 + pad] != 0) return 0;
    for (u32 i = 0; i < pad; i++) if (em[2 + i] != 0xFF) return 0;
    if (memcmp(em + 3 + pad, di, 19)) return 0;
    return memcmp(em + 3 + pad + 19, hash, hl) == 0;
}

/* ----------------------------------------------------------- ECDSA verify */
struct ecc { int ok, L, bytes; struct mpm fp, fn; u32 gx[12], gy[12], bm[12], one[12]; };
static struct ecc tc_ec[2];
struct ecp { u32 x[12], y[12], z[12]; };
static struct ecc *ec_get(int id) {                 /* id 2 = P-256, 3 = P-384 */
    struct ecc *c = &tc_ec[id - 2];
    if (c->ok) return c;
    int by = id == 2 ? 32 : 48;
    const u8 *p = id == 2 ? p256_p : p384_p, *b = id == 2 ? p256_b : p384_b, *n = id == 2 ? p256_n : p384_n, *g = id == 2 ? p256_g : p384_g;
    c->L = by / 4; c->bytes = by;
    if (!mpm_init(&c->fp, p, (u32)by) || !mpm_init(&c->fn, n, (u32)by)) return 0;
    u32 t[12];
    mp_load(t, c->L, g, (u32)by); mpm_to(&c->fp, c->gx, t);
    mp_load(t, c->L, g + by, (u32)by); mpm_to(&c->fp, c->gy, t);
    mp_load(t, c->L, b, (u32)by); mpm_to(&c->fp, c->bm, t);
    for (int i = 0; i < c->L; i++) t[i] = 0;
    t[0] = 1; mpm_to(&c->fp, c->one, t);
    c->ok = 1; return c;
}
#define FE(c, op, ...) mpm_##op(&(c)->fp, __VA_ARGS__)
static void ec_dbl(const struct ecc *c, struct ecp *r, const struct ecp *p) {
    int L = c->L;
    if (mp_iszero(p->z, L)) { *r = *p; return; }
    u32 d[12], g[12], be[12], al[12], t1[12], t2[12], x3[12], y3[12], z3[12];
    FE(c, mul, d, p->z, p->z); FE(c, mul, g, p->y, p->y); FE(c, mul, be, p->x, g);
    FE(c, subm, t1, p->x, d); FE(c, addm, t2, p->x, d); FE(c, mul, al, t1, t2);
    FE(c, addm, t1, al, al); FE(c, addm, al, t1, al);                         /* alpha = 3 (x-d)(x+d) */
    FE(c, mul, x3, al, al); FE(c, addm, t1, be, be); FE(c, addm, t1, t1, t1); FE(c, addm, t2, t1, t1);   /* t2 = 8 beta */
    FE(c, subm, x3, x3, t2);
    FE(c, addm, z3, p->y, p->z); FE(c, mul, z3, z3, z3); FE(c, subm, z3, z3, g); FE(c, subm, z3, z3, d);
    FE(c, subm, t1, t1, x3);                                                  /* 4 beta - x3 */
    FE(c, mul, y3, al, t1); FE(c, mul, g, g, g); FE(c, addm, g, g, g); FE(c, addm, g, g, g); FE(c, addm, g, g, g);
    FE(c, subm, y3, y3, g);
    memcpy(r->x, x3, sizeof x3); memcpy(r->y, y3, sizeof y3); memcpy(r->z, z3, sizeof z3);
}
static void ec_add(const struct ecc *c, struct ecp *r, const struct ecp *p, const struct ecp *q) {
    int L = c->L;
    if (mp_iszero(p->z, L)) { *r = *q; return; }
    if (mp_iszero(q->z, L)) { *r = *p; return; }
    u32 z1[12], z2[12], u1[12], u2[12], s1[12], s2[12], h[12], rr[12], t[12], h2[12], h3[12], x3[12], y3[12], z3[12];
    FE(c, mul, z1, p->z, p->z); FE(c, mul, z2, q->z, q->z);
    FE(c, mul, u1, p->x, z2); FE(c, mul, u2, q->x, z1);
    FE(c, mul, t, q->z, z2); FE(c, mul, s1, p->y, t);
    FE(c, mul, t, p->z, z1); FE(c, mul, s2, q->y, t);
    if (!mp_cmp(u1, u2, L)) {
        if (!mp_cmp(s1, s2, L)) ec_dbl(c, r, p);
        else { for (int i = 0; i < 12; i++) r->z[i] = 0; }
        return;
    }
    FE(c, subm, h, u2, u1); FE(c, subm, rr, s2, s1);
    FE(c, mul, h2, h, h); FE(c, mul, h3, h2, h);
    FE(c, mul, t, u1, h2);                                                    /* u1 h^2 */
    FE(c, mul, x3, rr, rr); FE(c, subm, x3, x3, h3); FE(c, subm, x3, x3, t); FE(c, subm, x3, x3, t);
    FE(c, subm, t, t, x3); FE(c, mul, y3, rr, t); FE(c, mul, t, s1, h3); FE(c, subm, y3, y3, t);
    FE(c, mul, z3, p->z, q->z); FE(c, mul, z3, z3, h);
    memcpy(r->x, x3, sizeof x3); memcpy(r->y, y3, sizeof y3); memcpy(r->z, z3, sizeof z3);
}
/* sig r,s and public point X||Y as big-endian bytes; hash = digest of the signed data */
static int ecdsa_verify(int curve, const u8 *pub, u32 publ, const u8 *hash, u32 hl, const u8 *rb, u32 rl, const u8 *sb, u32 sl) {
    struct ecc *c = ec_get(curve);
    if (!c) return 0;
    int L = c->L; u32 by = (u32)c->bytes;
    if (publ != 2 * by) return 0;
    while (rl && !*rb) { rb++; rl--; }
    while (sl && !*sb) { sb++; sl--; }
    if (!rl || !sl || rl > by || sl > by) return 0;
    u32 r[12], s[12], e[12], w[12], u1[12], u2[12], t[12];
    mp_load(r, L, rb, rl); mp_load(s, L, sb, sl);
    if (mp_cmp(r, c->fn.n, L) >= 0 || mp_cmp(s, c->fn.n, L) >= 0) return 0;
    if (hl > by) hl = by;
    mp_load(e, L, hash, hl);
    if (mp_cmp(e, c->fn.n, L) >= 0) mp_sub(e, e, c->fn.n, L);
    /* w = s^-1 mod n (Fermat) */
    u32 nm2[12]; memcpy(nm2, c->fn.n, sizeof nm2); u32 two[12] = { 2 }; mp_sub(nm2, nm2, two, L);
    mpm_to(&c->fn, t, s); mpm_exp(&c->fn, w, t, nm2, c->bytes * 8);        /* w in Montgomery form */
    mpm_mul(&c->fn, u1, e, w); mpm_mul(&c->fn, u2, r, w);                    /* plain u1 = e/s, u2 = r/s */
    /* public key point, checked to be on the curve */
    struct ecp q, g, gq, acc;
    u32 qx[12], qy[12];
    mp_load(qx, L, pub, by); mp_load(qy, L, pub + by, by);
    if (mp_cmp(qx, c->fp.n, L) >= 0 || mp_cmp(qy, c->fp.n, L) >= 0) return 0;
    mpm_to(&c->fp, q.x, qx); mpm_to(&c->fp, q.y, qy); memcpy(q.z, c->one, sizeof q.z);
    { u32 y2[12], x3[12], ax[12], rhs[12];
      FE(c, mul, y2, q.y, q.y); FE(c, mul, x3, q.x, q.x); FE(c, mul, x3, x3, q.x);
      FE(c, addm, ax, q.x, q.x); FE(c, addm, ax, ax, q.x);
      FE(c, subm, rhs, x3, ax); FE(c, addm, rhs, rhs, c->bm);
      if (mp_cmp(y2, rhs, L)) return 0; }
    memcpy(g.x, c->gx, sizeof g.x); memcpy(g.y, c->gy, sizeof g.y); memcpy(g.z, c->one, sizeof g.z);
    ec_add(c, &gq, &g, &q);
    for (int i = 0; i < 12; i++) acc.z[i] = acc.x[i] = acc.y[i] = 0;
    for (int i = c->bytes * 8 - 1; i >= 0; i--) {
        ec_dbl(c, &acc, &acc);
        int b1 = (u1[i >> 5] >> (i & 31)) & 1, b2 = (u2[i >> 5] >> (i & 31)) & 1;
        if (b1 && b2) ec_add(c, &acc, &acc, &gq);
        else if (b1) ec_add(c, &acc, &acc, &g);
        else if (b2) ec_add(c, &acc, &acc, &q);
    }
    if (mp_iszero(acc.z, L)) return 0;
    u32 zi[12], z2[12], xa[12], pm2[12];
    memcpy(pm2, c->fp.n, sizeof pm2); mp_sub(pm2, pm2, two, L);
    mpm_exp(&c->fp, zi, acc.z, pm2, c->bytes * 8);
    FE(c, mul, z2, zi, zi); FE(c, mul, xa, acc.x, z2); mpm_from(&c->fp, xa, xa);
    if (mp_cmp(xa, c->fn.n, L) >= 0) mp_sub(xa, xa, c->fn.n, L);
    return mp_cmp(xa, r, L) == 0;
}
/* ECDH on P-256 / P-384 (uncompressed points as X||Y).  Plain double-and-add: the private key is used for one connection only. */
static void ec_mul(const struct ecc *c, struct ecp *r, const struct ecp *p, const u32 *k, int bits) {
    struct ecp acc;
    for (int i = 0; i < 12; i++) acc.x[i] = acc.y[i] = acc.z[i] = 0;
    for (int i = bits - 1; i >= 0; i--) { ec_dbl(c, &acc, &acc); if ((k[i >> 5] >> (i & 31)) & 1) ec_add(c, &acc, &acc, p); }
    *r = acc;
}
static int ec_affine(const struct ecc *c, const struct ecp *p, u8 *x, u8 *y) {         /* 0 when p is the point at infinity */
    if (mp_iszero(p->z, c->L)) return 0;
    u32 zi[12], z2[12], z3[12], t[12], two[12] = { 2 }, pm2[12];
    memcpy(pm2, c->fp.n, sizeof pm2); mp_sub(pm2, pm2, two, c->L);
    mpm_exp(&c->fp, zi, p->z, pm2, c->bytes * 8);
    FE(c, mul, z2, zi, zi); FE(c, mul, z3, z2, zi);
    FE(c, mul, t, p->x, z2); mpm_from(&c->fp, t, t); mp_store(x, (u32)c->bytes, t, c->L);
    FE(c, mul, t, p->y, z3); mpm_from(&c->fp, t, t); mp_store(y, (u32)c->bytes, t, c->L);
    return 1;
}
static int ecdh_pub(int curve, const u8 *priv, u8 *xy) {
    struct ecc *c = ec_get(curve); if (!c) return 0;
    struct ecp g, r; u32 k[12];
    memcpy(g.x, c->gx, sizeof g.x); memcpy(g.y, c->gy, sizeof g.y); memcpy(g.z, c->one, sizeof g.z);
    mp_load(k, c->L, priv, (u32)c->bytes);
    ec_mul(c, &r, &g, k, c->bytes * 8);
    return ec_affine(c, &r, xy, xy + c->bytes);
}
static int ecdh_shared(int curve, const u8 *priv, const u8 *xy, u8 *out) {         /* peer point is checked to be on the curve */
    struct ecc *c = ec_get(curve); if (!c) return 0;
    int L = c->L; u32 by = (u32)c->bytes, qx[12], qy[12], k[12];
    struct ecp q, r;
    mp_load(qx, L, xy, by); mp_load(qy, L, xy + by, by);
    if (mp_cmp(qx, c->fp.n, L) >= 0 || mp_cmp(qy, c->fp.n, L) >= 0) return 0;
    mpm_to(&c->fp, q.x, qx); mpm_to(&c->fp, q.y, qy); memcpy(q.z, c->one, sizeof q.z);
    { u32 y2[12], x3[12], ax[12], rhs[12];
      FE(c, mul, y2, q.y, q.y); FE(c, mul, x3, q.x, q.x); FE(c, mul, x3, x3, q.x);
      FE(c, addm, ax, q.x, q.x); FE(c, addm, ax, ax, q.x);
      FE(c, subm, rhs, x3, ax); FE(c, addm, rhs, rhs, c->bm);
      if (mp_cmp(y2, rhs, L)) return 0; }
    mp_load(k, L, priv, by);
    ec_mul(c, &r, &q, k, c->bytes * 8);
    u8 y[48];
    return ec_affine(c, &r, out, y);
}
#endif

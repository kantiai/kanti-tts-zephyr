/* SPDX-License-Identifier: Apache-2.0
 * Kanti Tiny voice engine 2 for a chip with one core, no FPU, no vector unit and little RAM (ESP32-C3). Same interface (kt.h) and the same
 * samples as engine/kt.c, bit for bit: every sum and product below stands in the same order and is rounded in the same way (kt_pf.h).
 *
 * What is different:
 *   - the tables stay in flash, already unpacked (kt_c3_tables.h); nothing is unpacked in RAM
 *   - a matrix is read in blocks of 32 inputs. For two inputs of eight frames all 64 weighted sums are made once; a byte of the matrix then picks the right ones,
 *     so one byte and four look-ups do 16 multiplications
 *   - the last rows of each pass are kept in a ring, not copied
 *   - the scratch of the network half and of the sound half is the same memory
 *   - in a pair of frames without voicing the voiced half is not computed; its result was never used
 *   - where only a rounded whole number goes on (the 8 bit inputs of the second product of a pass, the samples of the pulse train), the work is done in whole numbers with a known
 *     largest error, and again in exact floats when that error could change the rounding
 *   - on the chip the FFT, the spectra and the taps of the passes are in assembly (kt_rv32.S) */
#include <string.h>
#include "kt.h"
#include "g2p.h"
#include "kt_pf.h"
#ifndef KT_HOT                  /* small tables that are read all the time: in RAM */
#define KT_HOT
#endif
#ifndef KT_FAST                 /* the busy functions: in RAM */
#define KT_FAST
#endif
#ifdef KT_TICK
extern void kt_tick(int done, int total);      /* called often; frames of 8 ms made so far */
#define TICK() kt_tick(Q.at, Q.T)
#else
#define TICK() (void)0
#endif
#define COLD __attribute__((noinline))
#define NFFT 1024
#define NB 513
#define HOP 192
#define WIN 768
#define DP 128                  /* widths: text passes, 62.5 fps passes, 125 fps passes */
#define DA 128
#define DD 160
#define EMAX 656
#define XMAX 672
#define NW 8
#define NF (DA + 2 + NW)
#define RH 48
#define RN 24
#define RP 16
#define NC (RH + RN + RP)
#define NPH 171
#define HISTP 72                /* rows kept by the text passes, by the 62.5 fps passes, by the 125 fps passes */
#define HISTA 42
#define HISTD 60
#ifndef KT_F
#define KT_F 8                  /* tile: 125 fps frames per step (even) */
#endif
#define KW (KT_F + 1)
#define MX(a, b) ((a) > (b) ? (a) : (b))
typedef struct { const uint8_t *w; const pf *s, *b; const int32_t *f; uint16_t in, out; uint8_t ks; } kt_l3;      /* 3-bit weights in pairs; f: scales and offsets as whole numbers, for act() */
typedef struct { const int8_t *w; const pf *s, *b; uint16_t in, out; } kt_l8;
typedef struct { const pf *t, *g, *b, *r; const int8_t *w; const kt_l3 *up, *dn; uint8_t k, d; } kt_ps;      /* a pass: tap scales, gain, offset, output gain, taps */
typedef struct { const kt_ps *p; const pf *g; uint8_t n, D; } kt_st;
#include "kt_c3_tables.h"
/* a constant as a pf, worked out by the compiler */
#define KC(x) (__extension__({ const float f_ = (x); const union { float f; uint32_t u; } v_ = {f_}; (int32_t)((v_.u >> 31 ? 0u - ((v_.u & 0x7FFFFF) | 0x800000) : (v_.u & 0x7FFFFF) | 0x800000) << 7 | ((v_.u >> 23 & 255) - 40)); }))

const uint8_t kt_clz8[256] KT_HOT = {
#include "kt_clz8.inc"
};

/* ---- memory */
static union {
    struct { int32_t h[8 * EMAX], tab[4 * 16 * 64]; pf t[KW * DD], sx[8]; int8_t xq[8 * XMAX]; } n;                                             /* network half */
    struct { pf re[NFFT], im[NFFT], aH[2][NB], aN[2][NB], ph[2][NB], Y[4][NB]; int32_t xx[NC]; int8_t xq[2 * XMAX / 4]; pf sx[2]; } s;                 /* sound half */
} M;
static pf g_hist[MX(HISTP * DP, HISTA * DA + HISTD * DD)], g_ola[WIN];
#define RING 1024
static int16_t r_sh[RING], r_sn[RING];
typedef struct { uint32_t ph, rs; int src, T, n, done, at; int16_t K, rest; uint32_t flo, fhi; int32_t half; pf rK; kt_sink out; void *user; } kt_syn;
#define KT_REST 7               /* the last 56 ms after a mark such as . or , are silence: the voice is quiet by then, and would let a faint puff of noise rise at the very edge */
static int mark(int v) { return v >= ESP_PH_EXCL && v <= ESP_PH_QUEST; }
static kt_syn Q; static pf hz[64]; static uint8_t vu[64];

/* qa holds at most KT_F / 2 + 3 rows of two pitch frames each.
 * Keep the previous two frames as well for the five-tap filter. */
enum { pitch_ring = KT_F + 8 <= 32 ? 32 : 64, pitch_mask = pitch_ring - 1 };
const unsigned kt_ram_bytes = sizeof M + sizeof g_hist + sizeof g_ola + sizeof r_sh + sizeof r_sn + sizeof Q + sizeof hz + sizeof vu + KT_MAX_TOK * (DP + 5)
    + sizeof(pf) * (KW * (NF + DA + DD) + (KW + 1) * (NF + NC) + (KT_F / 2 + 3) * DA + pitch_ring) + pitch_ring + 1027;      /* everything this file keeps, for reports */

const uint8_t *const kt_big = d_up0_w; const unsigned kt_big_bytes = sizeof d_up0_w;      /* the largest table in flash, for a speed test */

/* ---- functions (the same steps as engine/kt_math.inc) */
static COLD pf rsqrt_(pf x) { pf y = u2p(0x5F3759DFu - (p2u(x) >> 1)); const pf h = pscale(x, -1); for (int i = 0; i < 3; i++) y = pmul(y, psub(KC(1.5f), pmul(pmul(h, y), y))); return y; }
static COLD pf recip_(pf x) { pf y = u2p(0x7EF311C7u - p2u(x)); for (int i = 0; i < 3; i++) y = pmul(y, psub(KC(2.0f), pmul(x, y))); return y; }
#ifdef __riscv
extern pf kt_exp1_rv(pf x);
#define exp_ kt_exp1_rv
#else
static COLD pf exp_(pf x) {
    const pf kf = pmul(x, KC(1.44269504f)); const int k = p2i(kf); const pf r = pmul(psub(kf, i2p(k)), KC(0.693147182f));
    pf p = padd(KC(0.0416666679f), pmul(r, KC(0.00833333377f))); p = padd(KC(0.166666672f), pmul(r, p)); p = padd(KC(0.5f), pmul(r, p)); p = padd(KC(1.0f), pmul(r, p)); p = padd(KC(1.0f), pmul(r, p)); return pscale(p, k);
}
#endif
static COLD pf log_(pf x) {
    uint32_t u = p2u(x); int e = (int)(u >> 23 & 255) - 127; pf m = u2p((u & 0x007FFFFFu) | 0x3F800000u); if (pless(KC(1.41421356f), m)) { m = pscale(m, -1); e++; }
    const pf t = pmul(psub(m, KC(1.0f)), recip_(padd(m, KC(1.0f)))), t2 = pmul(t, t);
    pf p = padd(KC(0.142857149f), pmul(t2, KC(0.111111112f))); p = padd(KC(0.2f), pmul(t2, p)); p = padd(KC(0.333333343f), pmul(t2, p)); p = padd(KC(1.0f), pmul(t2, p)); return padd(pmul(pscale(t, 1), p), pmul(i2p(e), KC(0.693147182f)));
}
PI pf s32(uint32_t p) { const pf *t = T_sin + (p >> 22); const pf a = t[0]; return padd(a, pmul(psub(t[1], a), pscale(i2p((int32_t)(p & 0x3FFFFFu)), -22))); }
PI void sincos_(pf x, pf *s, pf *c) { const int32_t p = p2i(pmul(x, KC(10430.3784f))); *s = s32((uint32_t)p << 16); *c = s32(((uint32_t)p << 16) + 0x40000000u); }
PI pf wide(int32_t n) { return fin(n, 116); }                                     /* any 32-bit whole number, rounded */

/* ---- FFT */
PI void sumdif(pf a, pf b, pf *s, pf *d) { uf x, y; usd(unp(a), unp(b), &x, &y); *s = pack(x); *d = pack(y); }
/* (xr + i xi) * (c - i s) */
#define TURN(xr, xi, wr, wi, r, i) { const int32_t cr_ = PM(xr), ci_ = PM(xi); const int er_ = PE(xr), ei_ = PE(xi); r = uadd(umul_(cr_, wr##m, er_ + wr##e), umul_(ci_, wi##m, ei_ + wi##e)); i = usub(umul_(ci_, wr##m, ei_ + wr##e), umul_(cr_, wi##m, er_ + wi##e)); }
#define WL(n, k) const pf n##_ = T_sin[k]; const int32_t n##m = PM(n##_); const int n##e = PE(n##_) - 86
#define PUT2(x, y, p, q) { uf s_, d_; usd(x, y, &s_, &d_); p = pack(s_); q = pack(d_); }
static COLD void swaps(pf *re, pf *im) { for (const uint16_t *p = T_swap; p < T_swap + 2 * SWAPS; p += 2) { const int i = p[0], j = p[1]; pf t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; } }      /* digits of the place in base 4, backwards */
#ifdef __riscv
extern void kt_fft_rv(pf *re, pf *im, const pf *sine);      /* kt_rv32.S: the same steps */
static void fftn(pf *re, pf *im) { swaps(re, im); kt_fft_rv(re, im, T_sin); }
#else
static void fftn(pf *re, pf *im) {
    swaps(re, im);
    for (pf *pr = re, *pi = im; pr < re + NFFT; pr += 4, pi += 4) {
        uf t0r, t1r, t0i, t1i, t2r, t3r, t2i, t3i; const pf b1r = pr[1], b1i = pi[1];
        usd(unp(pr[0]), unp(pr[2]), &t0r, &t1r); usd(unp(b1i), unp(pi[3]), &t2i, &t3i); PUT2(t1r, t3i, pr[1], t1r.a) const pf p3 = t1r.a;
        usd(unp(b1r), unp(pr[3]), &t2r, &t3r); pr[3] = p3; PUT2(t0r, t2r, pr[0], pr[2])
        usd(unp(pi[0]), unp(pi[2]), &t0i, &t1i); PUT2(t0i, t2i, pi[0], pi[2]) PUT2(t1i, t3r, pi[3], pi[1])
    }
    for (int len = 16; len <= NFFT; len <<= 2) {
        const int q = len >> 2, st = NFFT / len;
        for (int k = 0; k < q; k++) {
            WL(c1, k * st + 256); WL(s1, k * st); WL(c2, 2 * k * st + 256); WL(s2, 2 * k * st); WL(c3, 3 * k * st + 256); WL(s3, 3 * k * st);
            for (pf *pr = re + k, *pi = im + k; pr < re + NFFT; pr += len, pi += len) {
                pf *const r1 = pr + q, *const r2 = r1 + q, *const r3 = r2 + q, *const i1 = pi + q, *const i2 = i1 + q, *const i3 = i2 + q;
                uf b1r, b1i, b3r, b3i, br, bi, t0r, t1r, t0i, t1i, t2r, t3r, t2i, t3i;
                TURN(*r1, *i1, c1, s1, b1r, b1i) TURN(*r3, *i3, c3, s3, b3r, b3i) usd(b1r, b3r, &t2r, &t3r); usd(b1i, b3i, &t2i, &t3i);
                TURN(*r2, *i2, c2, s2, br, bi)
                usd(unp(*pr), br, &t0r, &t1r); PUT2(t0r, t2r, *pr, *r2) PUT2(t1r, t3i, *r1, *r3)
                usd(unp(*pi), bi, &t0i, &t1i); PUT2(t0i, t2i, *pi, *i2) PUT2(t1i, t3r, *i3, *i1)
            }
        }
    }
}
#endif

/* ---- matrix products: whole numbers, exact */
KT_FAST static __attribute__((noinline)) void quant(const pf *x, int n, int8_t *q, pf *sx) {      /* one row to 8 bits */
    uint32_t top = pkey(KC(1e-20f)); for (int i = 0; i < n; i++) { const uint32_t k = pkey(x[i]); if (k > top) top = k; }
    const pf m = key2p(top), inv = pmul(KC(127.0f), recip_(m)); *sx = pmul(m, KC(1.0f / 127.0f)); const int32_t mi = PM(inv); const int e0 = PE(inv);
    for (int i = 0; i < n; i++) {
        const pf v = x[i]; const int32_t h = mulh(PM(v), mi); const int j = 2 * PF_B - 18 - PE(v) - e0;       /* x * inv = h / 2^j, cut below */
        if (j > 30) { q[i] = 0; continue; }
        const int32_t half = 1 << (j - 1), r = h + half, t = r & ((1 << j) - 1);
        q[i] = (int8_t)(r >> j); if (RARE((uint32_t)(t + 64) < 128u || t > (1 << j) - 64)) q[i] = (int8_t)p2i(pmul(v, inv));      /* near a half: the slow way */
    }
}
/* 32 inputs, all rows, 8 or 4 frames: a byte of the matrix picks one of 64 sums for frames a and b (two 16 bit halves of a word); the same sum for the next two frames stands 256 bytes further on.
 * Y: the sums of row 0 for all frames, then those of row 1 ... */
#define LK(k, g) *(const int32_t *)(const void *)(p + 4 * (n32) * ((k) & 3) + 256 * (g) - 2048)
#define P8(k, B) { const char *p = B + w[k]; const int32_t a = LK(k, 0), b = LK(k, 1), c = LK(k, 2), d = LK(k, 3); s += a; r += b; t += c; u += d; }
#define P4(k, B) { const char *p = B + w[k]; const int32_t a = LK(k, 0), b = LK(k, 1); s += a; r += b; }
#define HALVES(s, i) { const int32_t a = (int16_t)s, b = (s - a) >> 16; if (first) { Y[i] = a; Y[i + 1] = b; } else { Y[i] += a; Y[i + 1] += b; } }
enum { n32 = 256 };
PI void pick(const uint8_t *w, const int32_t *T, int32_t *Y, int rows, int first) {
    const char *const A = (const char *)T + 2048, *const B = A + 4096, *const C = B + 4096, *const D = C + 4096;
    do {
        int32_t s = 0, r = 0, t = 0, u = 0; P8(0, A) P8(1, A) P8(2, A) P8(3, A) P8(4, B) P8(5, B) P8(6, B) P8(7, B) P8(8, C) P8(9, C) P8(10, C) P8(11, C) P8(12, D) P8(13, D) P8(14, D) P8(15, D)
        HALVES(s, 0) HALVES(r, 2) HALVES(t, 4) HALVES(u, 6) w += 16; Y += 8;
    } while (--rows);
}
KT_FAST static __attribute__((noinline)) void pick8(const uint8_t *w, const int32_t *T, int32_t *Y, int rows) { pick(w, T, Y, rows, 0); }
KT_FAST static __attribute__((noinline)) void pick8f(const uint8_t *w, const int32_t *T, int32_t *Y, int rows) { pick(w, T, Y, rows, 1); }
KT_FAST static __attribute__((noinline)) void pick4(const uint8_t *w, const int32_t *T, int32_t *Y, int rows) {
    const char *const A = (const char *)T + 2048, *const B = A + 4096, *const C = B + 4096, *const D = C + 4096; const int first = 0;
    do {
        int32_t s = 0, r = 0; P4(0, A) P4(1, A) P4(2, A) P4(3, A) P4(4, B) P4(5, B) P4(6, B) P4(7, B) P4(8, C) P4(9, C) P4(10, C) P4(11, C) P4(12, D) P4(13, D) P4(14, D) P4(15, D)
        HALVES(s, 0) HALVES(r, 2) w += 16; Y += 4;
    } while (--rows);
}
KT_FAST static __attribute__((noinline)) void sums(const int8_t *a, const int8_t *b, int32_t *T) {      /* the 64 sums of each of 16 pairs of inputs, frame a below, frame b above */
    for (int p = 0; p < 16; p++, a += 2, b += 2, T += 192) {
        const int32_t X = a[0] + (int32_t)((uint32_t)b[0] << 16), Y = a[1] + (int32_t)((uint32_t)b[1] << 16); int32_t r = -4 * X - 4 * Y;
        for (int j = 0; j < 8; j++, r += Y, T += 8) { int32_t s = r; T[0] = s; s += X; T[1] = s; s += X; T[2] = s; s += X; T[3] = s; s += X; T[4] = s; s += X; T[5] = s; s += X; T[6] = s; s += X; T[7] = s; }
    }
}
/* row o, frame j of W xq to h[o * WAY(J) + j]; whole numbers, J <= 8 frames */
#define WAY(J) ((J) > 4 ? 8 : 4)
static COLD void prod(const kt_l3 *l, int J) {
    const int st = (l->in + 31) & ~31, out = l->out; const uint8_t *w = l->w; int32_t *T = M.n.tab, *Y = M.n.h; const int8_t *q = M.n.xq;
    if (J & (WAY(J) - 1)) memset(M.n.xq + J * st, 0, (size_t)((WAY(J) - J) * st));
    if (J <= 4) memset(Y, 0, (size_t)(4 * out) * sizeof *Y);
    for (int c = 0; c < st; c += 32, w += 16 * out, q += 32) {
        sums(q, q + st, T); sums(q + 2 * st, q + 3 * st, T + 64); if (J <= 4) { pick4(w, T, Y, out); continue; }
        sums(q + 4 * st, q + 5 * st, T + 128); sums(q + 6 * st, q + 7 * st, T + 192); if (c) pick8(w, T, Y, out); else pick8f(w, T, Y, out);
    }
}
KT_FAST static __attribute__((noinline)) void finish(const kt_l3 *l, pf *Y, int J, int ys) {      /* sum * (input scale * row scale) + offset */
    const int32_t *n = M.n.h; const int way = WAY(J);
    for (int o = 0; o < l->out; o++, Y++, n += way) {
        const pf s = l->s[o], b = l->b ? l->b[o] : 0; const uf ub = unp(b); pf *y = Y;
        for (int j = 0; j < J; j++, y += ys) { const pf v = i2p(n[j]), c = pmul(M.n.sx[j], s); *y = b ? pack(uadd(umul(v, c), ub)) : pmul(v, c); }
    }
}
static COLD void quants(const pf *X, int J, int n, int xs) { const int st = (n + 31) & ~31; for (int j = 0; j < J; j++) { int8_t *q = M.n.xq + j * st; quant(X + j * xs, n, q, M.n.sx + j); memset(q + n, 0, (size_t)(st - n)); } }
/* Y[j] = W X[j] + b for J rows */
static COLD void lin(const kt_l3 *l, const pf *X, int J, int xs, pf *Y, int ys) {
    for (int m; J > 0; J -= m, X += m * xs, Y += m * ys) { m = J > 8 ? 8 : J; quants(X, m, l->in, xs); prod(l, m); finish(l, Y, m, ys); }
}
/* small matrices with 8-bit places: one row */
static COLD void lin8(const kt_l8 *l, const pf *x, pf *y) {
    quant(x, l->in, M.n.xq, M.n.sx); const int8_t *w = l->w;
    for (int o = 0; o < l->out; o++, w += l->in) { int32_t a = 0; for (int i = 0; i < l->in; i++) a += (int32_t)w[i] * M.n.xq[i]; y[o] = padd(pmul(i2p(a), pmul(M.n.sx[0], l->s[o])), l->b[o]); }
}
/* two frames at once; at most 48 inputs, weights of 4 bits, no row scale, no offset */
KT_FAST static __attribute__((noinline)) void lin4(const kt_l8 *l, const pf *x, int two, pf *ya, pf *yb) {
    const int n = l->in; int32_t *X = M.s.xx; int8_t *q = M.s.xq; quant(x, n, q, M.s.sx); if (two) quant(x + NC, n, q + n, M.s.sx + 1); else M.s.sx[1] = 0;
    for (int i = 0; i < n; i++) X[i] = q[i] + (two ? (int32_t)((uint32_t)q[n + i] << 16) : 0);
    const int8_t *w = l->w; const pf sa = M.s.sx[0], sb = M.s.sx[1];
    for (int o = 0; o < l->out; o++) {
        int32_t a = 0, b = 0;
        for (const int32_t *p = X, *e = X + n; p < e;) { int32_t s = 0; for (const int32_t *g = p + 8; p < g; p += 4, w += 4) s += w[0] * p[0] + w[1] * p[1] + w[2] * p[2] + w[3] * p[3]; const int32_t t = (int16_t)s; a += t; b += (s - t) >> 16; }
        *ya++ = pmul(i2p(a), sa); if (two) *yb++ = pmul(i2p(b), sb);
    }
}

/* ---- the passes. A pass keeps the last 2 * pad rows of its input, so it answers pad rows late. */
KT_FAST static __attribute__((noinline)) pf center(pf *x, int n, pf r) {      /* x - mean; returns the sum of squares */
    uf mu = unp(x[0]); for (int i = 1; i < n; i++) mu = uadd(mu, unp(x[i]));
    mu = unp(pmul(pack(mu), r)); uf v = U0; for (int i = 0; i < n; i++) { const pf d = pack(usub(unp(x[i]), mu)); x[i] = d; v = uadd(v, umul(d, d)); }
    return pack(v);
}
KT_FAST static __attribute__((noinline)) void scale2(pf *x, int n, pf v) { const int32_t m = PM(v); const int e = PE(v) - 86; for (; n; n--, x++) *x = pmul_(PM(*x), m, PE(*x) + e); }
static COLD pf unit(pf v, pf r) { return rsqrt_(padd(pmul(v, r), KC(1e-6f))); }
/* one row of the tapped input: for each channel the sum over k rows z[0 .. k-1] times the taps, times a scale */
#ifdef __riscv
extern void kt_taps_rv(pf *t, const pf *const *zz, const int8_t *w, const pf *a, int k, int D, const int32_t *tap);
static void taps(pf *t, const pf *const *zz, const int8_t *w, const pf *a, int k, int D) { kt_taps_rv(t, zz, w, a, k, D, T_tap); }
#else
static COLD void taps(pf *t, const pf *const *zz, const int8_t *w, const pf *a, int k, int D) {
    for (int i = 0; i < D * 4; i += 4) {
        const pf *const *z = zz; pf x = *(const pf *)(const void *)((const char *)*z++ + i); uf v = umul(x, T_int8[(uint8_t)*w++]);
        for (const pf *const *e = zz + k; z < e;) { x = *(const pf *)(const void *)((const char *)*z++ + i); v = uadd(v, umul(x, T_int8[(uint8_t)*w++])); }
        *t++ = pmul(pack(v), *a++);
    }
}
#endif
KT_FAST static __attribute__((noinline)) void scale1(pf *t, const pf *a, int D) { for (int i = 0; i < D; i++) t[i] = pmul(t[i], a[i]); }
/* x * v * g + b, each step rounded */
KT_FAST static __attribute__((noinline)) void gain(pf *t, pf v, const pf *g, const pf *b, int D) { const int32_t m = PM(v); const int e = PE(v) - 86; for (; D; D--, t++) *t = pack(uadd(umul(pmul_(PM(*t), m, PE(*t) + e), *g++), unp(*b++))); }
KT_FAST static __attribute__((noinline)) void add(pf *t, const pf *z, const pf *r, int D) { for (; D; D--, t++) *t = pack(uadd(unp(*z++), umul(*t, *r++))); }      /* z + t * r */
static COLD pf gelu(pf u) {      /* the table of engine/kt_math.inc, linear between its places */
    {
        const int eu = PE(u); int32_t s = PM(u) >> 1;                                /* u = s * 2^(eu - 116) */
        if (RARE(eu >= 89) && pkey(u) >= pkey(KC(6.0f))) return u < 0 ? 0 : u;               /* 89: numbers from 4 on */
        /* v = u + 6 as a whole number of 2^-24, rounded as a float: 24 bits, so multiples of 8 from 4 on, of 16 from 8 on, exact below */
        const int d = 92 - eu; int32_t v;                                                               /* s = u * 2^24 * 2^d */
        if (d > 30) v = (s > 0) - (s < 0); else { v = s >> d; if ((int32_t)((uint32_t)v << d) != s) v |= 1; }
        v = v * 1 + (6 << 24); int32_t t = v & 15;
        if (v >= 4 << 24) { if (v < 8 << 24) { t = v & 7; v += 4; if (t == 4 && (v & 8)) v -= 8; v &= ~7; } else { v += 8; if (t == 8 && (v & 16)) v -= 16; v &= ~15; } }
        const int i = v >> 18; uint32_t F = (uint32_t)(v & 0x3FFFF); const pf a = T_gelu[i]; if (!F) return a;
        int e = 86; F <<= 13; while (F < 1u << 30) { F <<= 1; e--; }
        return pack(uadd(unp(a), umul_((int32_t)F, PM(T_geld[i]), e + PE(T_geld[i]) - 86)));
    }
}
/* The hidden rows of a pass: sum * scale + offset, GELU, and the next product's 8 bit inputs from it. Only those 8 bits and the largest value go on, so the work is done in
 * whole numbers of 2^-24 that are at most E away from the floats of engine/kt.c; the largest value, and a value that lands so near a half that E could tip it, are done again exactly.
 * E, in those units: scales and sum are rounded 3 times (at most 3 * 64 for numbers below 64), the first whole-number product is cut (1.25 * 2^8 / 2), the later steps cost 2, u + 6 is
 * rounded to 8, all of it times the steepest slope 1.13, the table costs 3: 412 at most. */
#define ACT_E 512
static COLD pf act1(const kt_l3 *l, int o, int32_t n, pf sx) { const pf v = pmul(i2p(n), pmul(sx, l->s[o])); return gelu(l->b ? padd(v, l->b[o]) : v); }
KT_FAST static __attribute__((noinline)) int fixed(const int32_t *n, int way, const int32_t *f, int32_t fj, int x, int32_t *h, int out, uint16_t *top, int32_t *best) {      /* the rows; returns how many were near the largest so far, 99: a number was too large */
    int c = 0; int32_t hi = 0; const uint32_t lim = 0x80000000u >> (x ? x : 1);
    for (int o = 0; o < out; o++, f += 2, n += way) {
        const int32_t a = mulh((int32_t)((uint32_t)*n << 16), f[0]); if (RARE((uint32_t)a + lim >= 2 * lim)) return 99;
        const int32_t v = mulh((int32_t)((uint32_t)a << x), fj) + f[1]; int32_t y;
        if (LIKELY((uint32_t)v < 12u << 24)) { const int32_t *g = (const int32_t *)(const void *)((const char *)T_gfix + (v >> 15 & ~7)); y = g[0] + (int32_t)((int64_t)g[1] * (int64_t)(uint64_t)((uint32_t)v << 14) >> 32); }
        else y = v < 0 ? 0 : v - (6 << 24);
        h[o] = y; if (RARE(y > hi - 2 * ACT_E)) { if (c < 48) top[c] = (uint16_t)o; c++; if (y > hi) hi = y; }
    }
    *best = hi; return c;
}
KT_FAST static __attribute__((noinline)) int narrow(const int32_t *h, int out, int sh, int32_t iv, int32_t lim, int8_t *q, uint16_t *slow) {      /* to 8 bits; returns how many are too near a half */
    int c = 0; const uint32_t span = (1u << 22) - 2u * (uint32_t)lim;
    for (int o = 0; o < out; o++) { const int32_t y = mulh((int32_t)((uint32_t)h[o] << sh), iv) + (1 << 21); q[o] = (int8_t)(y >> 22); if (RARE((uint32_t)((y & 0x3FFFFF) - lim) >= span)) slow[c++] = (uint16_t)o; }
    return c;
}
static COLD void act(const kt_l3 *l, int J) {
    const int out = l->out, st = (out + 31) & ~31, way = WAY(J); int32_t *h = M.n.tab; uint16_t *slow = (uint16_t *)(void *)(h + EMAX), top[48];
    for (int j = 0; j < J; j++) {
        const int32_t *n = M.n.h + j; int8_t *q = M.n.xq + j * st; const pf sx = M.n.sx[j]; int32_t hi = 0; memset(q + out, 0, (size_t)(st - out));
        int k = PE(sx) - PF_B + 24 + 64 - 16 - l->ks, m24 = PM(sx) >> 7; if (m24 >> 24) { m24 >>= 1; k++; } const int x = k > 7 ? k - 7 : 0;      /* sx * 2^(24 + 64 - 16 - ks) = m24 * 2^k: the scale of the frame */
        const int c = x > 8 ? 99 : fixed(n, way, l->f, k > 7 ? m24 << 7 : k < -31 ? 0 : k < 0 ? m24 >> -k : m24 << k, x, h, out, top, &hi);
        if (c > 48 || hi < 1 << 22) { for (int o = 0; o < out; o++) h[o] = act1(l, o, n[o * way], sx); quant(h, out, q, M.n.sx + j);  continue; }      /* -0.17 is the lowest value of GELU, so from 0.25 on the largest is a positive one */
        uint32_t m = 0; for (int i = 0; i < c; i++) if (h[top[i]] >= hi - 2 * ACT_E) { const uint32_t v = pkey(act1(l, top[i], n[top[i] * way], sx)); if (v > m) m = v;  }
        const pf max = key2p(m), inv = pmul(KC(127.0f), recip_(max)); int sh = 0; while ((hi + ACT_E) >> (30 - sh) == 0) sh++;
        const int e = PE(inv) - PF_B + 30 - sh, s = narrow(h, out, sh, e < 0 ? (PM(inv) >> 7) >> -e : (PM(inv) >> 7) << e, p2i(pscale(inv, 6)) + 41, q, slow);
        for (int i = 0; i < s; i++) q[slow[i]] = (int8_t)p2i(pmul(act1(l, slow[i], n[slow[i] * way], sx), inv));
        M.n.sx[j] = pmul(max, KC(1.0f / 127.0f));
    }
}
typedef struct { pf *hist; uint8_t have[8], at[8]; int outn[8]; } kt_run;                           /* have: rows seen, no further than pad; at: the oldest row in the ring */
/* in: J rows in x (rows after the end of the sentence are zero); out: x holds the rows that became ready, scaled by the stack's last norm; returns their count */
static COLD int push(const kt_st *S, kt_run *R, pf *x, int J, int total) {
    const int D = S->D; const pf rD = recip_(i2p(D)); pf *hist = R->hist, *T = M.n.t;
    for (int i = 0; i < S->n; i++) {
        const kt_ps *p = S->p + i; const int c = p->k / 2, pad = c * p->d, H = 2 * pad, at = R->at[i];
        const int skip = pad - R->have[i] < J ? pad - R->have[i] : J; int m = J - skip; if (R->outn[i] + m > total) m = total - R->outn[i]; if (m < 0) m = 0;
#define ROW(q) ((q) < H ? hist + (at + (q) >= H ? at + (q) - H : at + (q)) * D : x + ((q) - H) * D)
        for (int j = 0; j < m; j++) {
            pf *t = T + j * D; const pf *z[7]; for (int n = 0; n < p->k; n++) z[n] = ROW(pad + skip + j + (n - c) * p->d);
            taps(t, z, p->w, p->t, p->k, D); { const pf v = center(t, D, rD); gain(t, unit(v, rD), p->g, p->b, D); }
        }
        if (m) {
            for (int j = 0, n; j < m; j += n) { pf *t = T + j * D; n = m - j > 8 ? 8 : m - j; quants(t, n, D, D); prod(p->up, n); TICK(); act(p->up, n); prod(p->dn, n); finish(p->dn, t, n, D); TICK(); }
            { for (int j = 0; j < m; j++) { add(T + j * D, ROW(pad + skip + j), p->r, D); } }
        }
        for (int j = J > H ? J - H : 0, a = at + j; j < J; j++, a++) { if (a >= H) a -= H; if (a >= H) a -= H; memcpy(hist + a * D, x + j * D, (size_t)D * sizeof(pf)); }
        R->at[i] = (uint8_t)((at + J) % H); hist += H * D; memcpy(x, T, (size_t)(m * D) * sizeof(pf));
        R->have[i] = (uint8_t)(R->have[i] + J > pad ? pad : R->have[i] + J); R->outn[i] += m; J -= skip; if (J <= 0) return 0;
        memset(x + m * D, 0, (size_t)((J - m) * D) * sizeof(pf));
    }
    for (int j = 0; j < J; j++) { pf *r = x + j * D; const pf v = center(r, D, rD); scale2(r, D, unit(v, rD)); scale1(r, S->g, D); }
    return J;
}

/* ---- the sound half */
/* one hop of source from frame centre i0 to i1: a pulse train with all harmonics up to 11 kHz at equal strength, sum of sin(kx) in closed form, and white noise */
static COLD uint32_t edge(int n) {      /* the largest frequency f, as a pkey, with f * n <= 11 kHz (product rounded) */
    const pf top = KC(11000.0f), m = i2p(n); uint32_t k = pkey(pmul(top, recip_(m)));
    while (!pless(top, pmul(key2p(k), m))) k++;
    while (pless(top, pmul(key2p(k), m))) k--;
    return k;
}
static COLD pf pulse(uint32_t ph, int K, pf gain) {      /* half of the sample is what counts: 2 * r_sh before rounding */
    const uint32_t h = ph >> 1; const pf d = s32(h); pf a;                                       /* half the angle */
    if (pless(KC(1e-3f), d)) a = pmul(pmul(s32((uint32_t)((uint64_t)ph * (uint32_t)K >> 1)), s32((uint32_t)((uint64_t)ph * (uint32_t)(K + 1) >> 1))), recip_(d));
    else a = pmul(pmul(wide((int32_t)ph), KC(1.46291804e-9f)), i2p(K * (K + 1) / 2));
    return pmul(a, gain);
}
PI int32_t s30(uint32_t p) {              /* s32 in units of 2^-30, at most 3 off before its own rounding */
    const pf *t = T_sin + (p >> 22), x = t[0], y = t[1]; const int32_t a = PM(x) >> ((87 - PE(x)) & 31), b = PM(y) >> ((87 - PE(y)) & 31);
    return a + (mulh((b - a) << 6, (int32_t)((p << 10) >> 1)) >> 5);
}
/* Only the rounded sample is kept, so pulse() is worked out in whole numbers. Y = half of pulse() in units of 2^-16. The floats are within 10 roundings (2^-24 each) of the true value, which
 * with the 3 units of d, at least 2^-6, makes less than |Y| / 2^20; s30, the cut products and the reciprocal cost less than 320 units. Closer to a half than that: pulse() decides. */
KT_FAST static __attribute__((noinline)) int32_t pulse16(uint32_t ph, int K, int32_t half) {      /* 1 << 30: undecided */
    int32_t D = s30(ph >> 1), z = 0; if (RARE(D < 1 << 24)) return 1 << 30;
    while (D < 1 << 29) { D <<= 1; z++; }
    const int32_t P = mulh(s30((uint32_t)((uint64_t)ph * (uint32_t)K >> 1)), s30((uint32_t)((uint64_t)ph * (uint32_t)(K + 1) >> 1)));
    int32_t r = (int32_t)(0x7FFFFFFFu / (uint32_t)(D >> 15)) << 13; r = mulh(r, ((1 << 28) - mulh(D, r)) << 3);      /* 1 / D: a division, one Newton step */
    const int32_t Y = (int32_t)((uint32_t)mulh(mulh(P << 2, r << 2) << 2, half) << z) + 32768, E = 320 + ((Y < 0 ? -Y : Y) >> 20);
    if (RARE((uint32_t)((Y & 65535) - E) >= (uint32_t)(65536 - 2 * E))) return 1 << 30;
    return Y >> 16;
}
static COLD void source(int i0, int i1, int s0, int s1) {
    const pf f0 = hz[i0 & 63], df = psub(hz[i1 & 63], f0); const int u0 = vu[i0 & 63], u1 = vu[i1 & 63]; int i = (s0 + HOP / 2) % HOP;
    for (int s = s0; s < s1; s++, i = i == HOP - 1 ? 0 : i + 1) {
        pf f = df ? padd(f0, pmul(df, T_hop[i])) : f0; uint32_t kf = pkey(f); if (RARE(kf < pkey(KC(40.0f)))) { f = KC(40.0f); kf = pkey(f); }      /* f > 0 */
        Q.ph += (uint32_t)p2i(pmul(f, KC(2796.20264f))) << 6; int v = 0;                              /* 2^32 / 24000 / 64 */
        if (u0 | u1) {
            if (RARE(kf <= Q.flo || kf > Q.fhi)) {                                                    /* K = the largest number of harmonics with f * K <= 11 kHz, at most 120 */
                int K = Q.K; while (K < 120 && !pless(KC(11000.0f), pmul(f, i2p(K + 1)))) K++; while (K > 1 && pless(KC(11000.0f), pmul(f, i2p(K)))) K--;
                Q.K = (int16_t)K; Q.rK = pscale(rsqrt_(i2p(K)), 12); Q.flo = K < 120 ? edge(K + 1) : 0; Q.fhi = K > 1 ? edge(K) : 0xFFFFFFFFu;
                Q.half = PM(Q.rK) >> (99 - PE(Q.rK));                                                      /* half the gain in units of 2^-19 */
            }
            v = u0 & u1 ? pulse16(Q.ph, Q.K, Q.half) : 1 << 30;
            if (RARE(v == 1 << 30)) v = p2i(pscale(pulse(Q.ph, Q.K, pmul(Q.rK, padd(i2p(u0), pmul(i2p(u1 - u0), T_hop[i])))), -1));
        }
        r_sh[s & (RING - 1)] = (int16_t)v; Q.rs = Q.rs * 1664525u + 1013904223u; r_sn[s & (RING - 1)] = (int16_t)((int32_t)Q.rs >> 16);
    }
}
static COLD int fill(const int16_t *r, int j, int k, pf *dst) {                             /* windowed source frame j times 2^k, reflected at both ends; 0 if silent. dst = 0: only look */
    int any = 0, t = j * HOP - WIN / 2; const int in = t >= 0 && t + WIN <= Q.n; if (dst) { memset(dst, 0, NFFT * sizeof(pf)); dst += (NFFT - WIN) / 2; }
    for (int i = 0; i < WIN; i++, t++) { int u = t; if (!in) { if (u < 0) u = -u; if (u >= Q.n) u = 2 * (Q.n - 1) - u; if (u < 0) u = 0; } const int v = r[u & (RING - 1)]; any |= v; if (dst && v) dst[i] = pmul(pscale(i2p(v), k), T_win[i]); }
    return any;
}
static COLD void emit(int j) {                                                           /* the 192 samples that frame j completes */
    int16_t pcm[HOP]; int k = 0; const int s0 = j * HOP - WIN / 2;
    for (int i = 0; i < HOP; i++) {
        const int s = s0 + i; if (s < 0 || s >= Q.n) continue;
        pf r = KC(1.0f / 1.5f); if (j < 4 || j > Q.T) { pf ws = 0; for (int q = j > 3 ? j - 3 : 0; q <= Q.T && q * HOP - WIN / 2 <= s; q++) { const int t = s - q * HOP + WIN / 2; if (t < WIN) ws = padd(ws, pmul(T_win[t], T_win[t])); } r = pless(KC(1e-11f), ws) ? recip_(ws) : 0; }
        const int c = s >= Q.n - Q.rest ? 0 : p2i(pmul(pmul(g_ola[i], r), KC(KTC_GAIN * 32768.0f))); pcm[k++] = (int16_t)(c > 32767 ? 32767 : c < -32768 ? -32768 : c);
    }
    if (k) { Q.out(pcm, k, Q.user); Q.done += k; }
    memmove(g_ola, g_ola + HOP, (WIN - HOP) * sizeof(pf)); memset(g_ola + WIN - HOP, 0, HOP * sizeof(pf));
}
/* two one-sided spectra -> two real frames times NFFT: re <- a, im <- b (Ai = 0: real, even spectra) */
static COLD void join2(const pf *Ar, const pf *Ai, const pf *Br, const pf *Bi) {
    pf *re = M.s.re, *im = M.s.im;
    for (int k = 0; k < NB; k++) {
        const int m = (NFFT - k) & (NFFT - 1); if (!Ai || !k || k == NB - 1) { re[k] = re[m] = Ar[k]; im[k] = im[m] = Br[k]; continue; }
        sumdif(Ar[k], Bi[k], &re[m], &re[k]); sumdif(Br[k], Ai[k], &im[k], &im[m]);
    }
    fftn(im, re);
}
#ifdef __riscv
extern void kt_bins_rv(const pf *re, const pf *im, const pf *an, const pf *ah, const pf *ph, pf *yr, pf *yi, const pf *sine);
static void bins(int r, int v) { kt_bins_rv(M.s.re, M.s.im, M.s.aN[r], v ? M.s.aH[r] : 0, M.s.ph[r], M.s.Y[2 * r], M.s.Y[2 * r + 1], T_sin); }
#else
static COLD void bins(int r, int v) {      /* spectrum of the source frame in re, im -> times the two filters -> Y */
    const pf *re = M.s.re, *im = M.s.im; pf *yr = M.s.Y[2 * r], *yi = M.s.Y[2 * r + 1];
    for (int b = 0; b < NB; b++) {
        const int m = (NFFT - b) & (NFFT - 1); pf Ar, Ai, Br, Bi; sumdif(re[b], re[m], &Ar, &Bi); sumdif(im[b], im[m], &Br, &Ai);
        const pf mn = exp_(M.s.aN[r][b]); pf x = pmul(mn, pscale(Br, -1)), y = pmul(mn, pneg(pscale(Bi, -1)));
        if (v) { pf s, c; const pf g = exp_(M.s.aH[r][b]); sincos_(M.s.ph[r][b], &s, &c); s = pmul(s, g); c = pmul(c, g); Ar = pscale(Ar, -1); Ai = pscale(Ai, -1); x = padd(x, psub(pmul(c, Ar), pmul(s, Ai))); y = padd(y, padd(pmul(c, Ai), pmul(s, Ar))); }
        yr[b] = x; yi[b] = y;
    }
}
#endif
static COLD void frames2(int j, const pf *C, int two) {                                /* frames j and j + 1 (two = 0: only j) */
    pf x[2 * NC]; const int nr = two + 1, any = fill(r_sh, j, 0, 0) | (two ? fill(r_sh, j + 1, 0, 0) : 0); const pf six = KC(6.0f), low = KC(-12.0f);
    for (int r = 0; r < nr; r++) for (int k = 0; k < NC; k++) x[r * NC + k] = pmul(pmul(C[r * NC + k], bs_k[k]), bs_all[0]);
    lin4(&l_BN, x + RH, two, M.s.aN[0], M.s.aN[1]); for (int r = 0; r < nr; r++) for (int b = 0; b < NB; b++) { const pf a = padd(M.s.aN[r][b], mean_n[b]); M.s.aN[r][b] = pless(six, a) ? six : a; }
    if (any) {
        lin4(&l_BH, x, two, M.s.aH[0], M.s.aH[1]); if (!two) memset(M.s.aH[1], 0, sizeof M.s.aH[1]);
        for (int r = 0; r < nr; r++) for (int b = 0; b < NB; b++) { const pf a = padd(M.s.aH[r][b], mean_h[b]); M.s.aH[r][b] = pless(six, a) ? six : pless(a, low) ? low : a; }
        /* phase: alpha x minimum phase + beta + a learned part below 4 kHz */
        { join2(M.s.aH[0], 0, M.s.aH[1], 0); pf *re = M.s.re; pf *im = M.s.im; for (int i = 0; i <= NFFT / 2; i++) { const int k = i == 0 || i == NFFT / 2 ? -10 : -9; re[i] = pscale(re[i], k); im[i] = pscale(im[i], k); }
            memset(re + NFFT / 2 + 1, 0, (NFFT / 2 - 1) * sizeof(pf)); memset(im + NFFT / 2 + 1, 0, (NFFT / 2 - 1) * sizeof(pf)); fftn(re, im);
            for (int k = 0; k < NB; k++) { const int m = (NFFT - k) & (NFFT - 1); M.s.ph[0][k] = pscale(psub(im[k], im[m]), -1); M.s.ph[1][k] = pscale(psub(re[m], re[k]), -1); } }
        pf *rp = M.s.Y[0]; lin4(&l_BP, x + RH + RN, two, rp, rp + NPH);
        for (int r = 0; r < nr; r++) for (int b = 0; b < NB; b++) { pf p = padd(pmul(M.s.ph[r][b], ph_a[b]), ph_b[b]); if (b < NPH) p = padd(p, rp[r * NPH + b]); M.s.ph[r][b] = p; }
    }
    TICK();
    for (int r = 0; r < nr; r++) { int v = 0; { v = fill(r_sh, j + r, -19, M.s.re); fill(r_sn, j + r, -23, M.s.im); } fftn(M.s.re, M.s.im); bins(r, v); TICK(); }
    if (!two) memset(M.s.Y[2], 0, 2 * sizeof M.s.Y[0]);
    join2(M.s.Y[0], M.s.Y[1], M.s.Y[2], M.s.Y[3]);
    { for (int r = 0; r < nr; r++) { const pf *y = (r ? M.s.im : M.s.re) + (NFFT - WIN) / 2; for (int i = 0; i < WIN; i++) g_ola[i] = padd(g_ola[i], pscale(pmul(y[i], T_win[i]), -10)); emit(j + r); } }
}
typedef struct { int j, n, last; pf C[(KW + 1) * NC]; } kt_job;
static COLD void synth_job(const kt_job *q) {
    for (int k = 0; k < q->n; k += 2) {
        const int two = k + 1 < q->n, end = q->last && k + 2 >= q->n; int need = (q->j + k + two) * HOP + WIN / 2; if (need > Q.n || end) need = Q.n;
        while (Q.src < need) { int i0 = Q.src < HOP / 2 ? 0 : (Q.src - HOP / 2) / HOP, i1 = i0 + 1 < Q.T ? i0 + 1 : Q.T - 1, e = (i0 + 1) * HOP + HOP / 2; if (Q.src < HOP / 2) { i1 = 0; e = HOP / 2; } if (e > need) e = need; source(i0, i1, Q.src, e); Q.src = e; }
        Q.at = q->j + k; frames2(q->j + k, q->C + k * NC, two);
        TICK();
    }
    if (q->last) { emit(q->j + q->n); emit(q->j + q->n + 1); }
}

/* ---- the network half */
static int8_t g_enc[KT_MAX_TOK * DP]; static pf g_es[KT_MAX_TOK];               /* encoder output, 8 bits and a scale per symbol */
static union { pf enc[KW * DP]; struct { pf xa[KW * NF], za[KW * DA], xd[KW * DD]; } s; } X;      /* the rows of one tile on their way */
static pf g_slow = 0x40000057;  /* 1.0, KC() is not a constant. Durations times this, as in engine/kt.c. The division is the compiler's soft float; it is linked only when a program calls kt_speed() */
void kt_speed(float speed) { g_slow = f2p(speed > 2.0f ? 0.5f : speed >= 0.5f ? 1.0f / speed : speed > 0.0f ? 2.0f : 1.0f); }
static COLD void encode(const uint8_t *ids, int L, uint8_t *dur) {
    pf *x = X.enc; const int D = DP; pf mu[DP] = {0}; int ask = 0, exc = 0, mark = -1;
    kt_run R; memset(&R, 0, sizeof R); R.hist = g_hist; memset(g_hist, 0, sizeof g_hist); int in = 0, out = 0; const pf r32 = KC(0.03125f), r16 = KC(0.0625f), one = KC(1.0f);
    for (int go = 0; go < 2; go++) for (int i = 0; go ? out < L : i < L;) {                 /* first the mean over the sentence, then the passes */
        const int m = go ? KT_F : 1; if (go) memset(x, 0, sizeof X.enc);
        for (int k = 0; k < m; k++) {
            const int t = go ? in + k : i; if (t >= L) break; pf *r = x + k * D; const int v = ids[t]; const int8_t *w = emb_w + v * D; const pf s = emb_s[v]; for (int c = 0; c < D; c++) r[c] = pmul(i2p(w[c]), s);
            if (t > mark || !t) { mark = t; while (mark < L - 1 && ids[mark] != ESP_PH_DOT && ids[mark] != ESP_PH_QUEST && ids[mark] != ESP_PH_EXCL) mark++; ask = ids[mark] == ESP_PH_QUEST; exc = ids[mark] == ESP_PH_EXCL; }   /* the end mark of this symbol's own sentence */
            const pf a = ask ? ctx_s[0] : 0, b = exc ? ctx_s[1] : 0, n0 = t < 32 ? pmul(psub(one, pmul(i2p(t), r32)), ctx_s[2]) : 0, n1 = L - 1 - t < 32 ? pmul(psub(one, pmul(i2p(L - 1 - t), r32)), ctx_s[3]) : 0;
            const pf n5 = ask && mark - t < 16 ? pmul(psub(one, pmul(i2p(mark - t), r16)), ctx_s[5]) : 0; const int8_t *cx = ctx_w;
            for (int c = 0; c < D; c++) r[c] = padd(r[c], pmul(i2p(cx[5 * D + c]), n5));
            for (int c = 0; c < D; c++) {
                pf y = padd(pmul(i2p(cx[c]), a), pmul(i2p(cx[D + c]), b)); y = padd(y, pmul(i2p(cx[2 * D + c]), n0)); y = padd(y, pmul(i2p(cx[3 * D + c]), n1)); r[c] = padd(r[c], y);
                if (go) r[c] = padd(r[c], pmul(mu[c], pmul(i2p(cx[4 * D + c]), ctx_s[4]))); else mu[c] = padd(mu[c], r[c]);
            }
        }
        if (!go) { i++; if (i == L) { const pf n = recip_(i2p(L)); for (int c = 0; c < D; c++) mu[c] = pmul(mu[c], n); } TICK(); continue; }
        in += m; const int n = push(&s_enc, &R, x, m, L);
        for (int j = 0; j < n && out < L; j++, out++) {
            const pf *r = x + j * D; pf ld; lin8(&l_dur, r, &ld); const pf len = psub(exp_(ld), one); int v = p2i(pmul(len, g_slow));
            if (v < 1 && p2i(len) > 0) v = 1;          /* no sound is lost at high speed */
            dur[out] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v); quant(r, D, g_enc + out * D, g_es + out);
        }
    }
}

void kt_init(void) {}
COLD int kt_ids(const uint8_t *ids, int L, uint32_t seed, kt_sink out, void *user) {
    static uint8_t dur[KT_MAX_TOK]; static pf f[(KW + 1) * NF], qa[(KT_F / 2 + 3) * DA], lr[pitch_ring]; static uint8_t vr[pitch_ring]; static kt_job job; pf *xa = X.s.xa, *za = X.s.za, *xd = X.s.xd, *g = X.s.xa;
    if (L < 2 || L > KT_MAX_TOK) return -1;
    memset(&Q, 0, sizeof Q); encode(ids, L, dur); int T2 = 0; for (int i = 0; i < L; i++) T2 += dur[i];
    if (T2 < 8) return -2;
    const int T = 2 * T2, J = T + 1, F2 = KT_F / 2; kt_run ra, rd; memset(&ra, 0, sizeof ra); memset(&rd, 0, sizeof rd); ra.hist = g_hist; rd.hist = g_hist + HISTA * DA;
    memset(g_hist, 0, sizeof g_hist); memset(g_ola, 0, sizeof g_ola); memset(f, 0, sizeof f); Q.rs = seed ? seed : 1u; Q.T = T; Q.n = T * HOP; Q.rest = mark(ids[L - 2]) ? KT_REST * HOP : 0; Q.out = out; Q.user = user;
    int tok = 0, r = 0, in2 = 0, a_in = 0, a_out = 0, qn = 0, d_in = 0, d_out = 0; job.n = 0; job.j = 0;
    while (d_out < J) {
        /* 62.5 fps: up to F2 rows in; every row is its symbol's encoding and the place inside the symbol */
        int real = 0; for (; real < F2 && in2 + real < T2; real++) {
            pf *u = xa + real * (DP + 4); while (r >= dur[tok]) { tok++; r = 0; }
            const pf ln = i2p(dur[tok]), rel = padd(i2p(r), KC(0.5f)), q = recip_(ln), s = g_es[tok]; const int8_t *e = g_enc + tok * DP; for (int c = 0; c < DP; c++) u[c] = pmul(i2p(e[c]), s);
            u[DP] = pmul(rel, q); u[DP + 1] = psub(KC(1.0f), pmul(rel, q)); u[DP + 2] = pmul(log_(ln), KC(1.0f / 3.0f)); u[DP + 3] = pless(rel, pscale(ln, -1)) ? KC(1.0f) : 0; r++;
        }
        memset(za, 0, sizeof X.s.za); if (real) lin(&l_fin, xa, real, DP + 4, za, DA);
        in2 += F2; int na = push(&s_a, &ra, za, F2, T2); if (na > T2 - a_in) na = T2 - a_in;
        /* pitch and voicing; a row waits in qa until the 2 frames after it are known (5-tap pitch filter over voiced frames) */
        if (na > 0) {
            memcpy(qa + qn * DA, za, (size_t)(na * DA) * sizeof(pf));
            for (int j = 0; j < na; j++) { pf pv[4]; lin8(&l_pit, za + j * DA, pv); for (int k = 0; k < 2; k++) { const int t = 2 * (a_in + j) + k; lr[t & pitch_mask] = pv[2 * k]; vr[t & pitch_mask] = pv[2 * k + 1] > 0; } }
            a_in += na; qn += na;
        }
        na = a_in == T2 ? qn : qn - 1; if (na > F2) na = F2;
        /* f row 0 = the frame before this tile; rows 1.. = new 125 fps frames; conditioning row j = mean(frame j-1, frame j) */
        int nn = 0, rows = 0;
        for (int k = 0; k < 2 * na; k++) {
            const int t = 2 * a_out + k; pf *v = f + (1 + nn) * NF, lf = lr[t & pitch_mask]; const int on = vr[t & pitch_mask]; nn++;
            if (on) { static const uint8_t K5[5] = {1, 3, 4, 3, 1}; pf a = 0; int b = 0; for (int q = -2; q <= 2; q++) if (t + q >= 0 && t + q < T && vr[(t + q) & pitch_mask]) { a = padd(a, pmul(i2p(K5[q + 2]), lr[(t + q) & pitch_mask])); b += K5[q + 2]; } lf = pmul(a, recip_(i2p(b))); }
            hz[t & 63] = pmul(KC(200.0f), exp_(pmul(lf, KC(0.693147182f)))); vu[t & 63] = (uint8_t)on; memcpy(v, qa + (k >> 1) * DA, DA * sizeof(pf)); v[DA] = k & 1 ? KC(1.0f) : KC(-1.0f); v[DA + 1] = i2p(on);
            for (int w = 0; w < NW / 2; w++) { pf s = 0, c = 0; if (on) sincos_(pmul(pmul(lf, i2p(w + 1)), KC(1.57079633f)), &s, &c); v[DA + 2 + w] = s; v[DA + 2 + NW / 2 + w] = c; }
        }
        if (nn) {
            if (a_out == 0) memcpy(f, f + NF, NF * sizeof(pf));
            a_out += na; qn -= na; memmove(qa, qa + na * DA, (size_t)(qn * DA) * sizeof(pf));
            for (int k = 0; k < nn; k++, rows++) for (int i = 0; i < NF; i++) g[rows * NF + i] = pscale(padd(f[k * NF + i], f[(k + 1) * NF + i]), -1);
            memcpy(f, f + nn * NF, NF * sizeof(pf)); if (a_out == T2) { memcpy(g + rows * NF, f, NF * sizeof(pf)); rows++; }        /* conditioning row T = frame T-1 */
            lin(&l_cin, g, rows, NF, xd, DD);
        }
        d_in += rows; if (d_in >= J && rows < KT_F) { memset(xd + rows * DD, 0, (size_t)((KT_F - rows) * DD) * sizeof(pf)); rows = KT_F; }
        if (!rows) continue;
        int nd = push(&s_d, &rd, xd, rows, J); if (nd > J - d_out) nd = J - d_out;
        if (nd <= 0) continue;
        /* the sound half of this tile: an even number of frames (an odd one waits for the next tile) */
        lin(&l_out, xd, nd, DD, job.C + job.n * NC, NC); job.n += nd; d_out += nd; job.last = d_out == J; const int keep = job.last ? 0 : job.n & 1;
        job.n -= keep; synth_job(&job); job.j += job.n; if (keep) memcpy(job.C, job.C + job.n * NC, NC * sizeof(pf)); job.n = keep;
    }
    return Q.done;
}

/* "What time is it?" ends low, like a statement; "Is it late?" ends high. The first kind gets a full stop in place of its question mark */
static COLD void questions(uint8_t *p, int n) {
    static const char T[] = "1\x1b\x2d\x18\0" "1\x1b\x25\x29\0" "1\x1b\x28\x18\x2b\0" "1\x1b\x09\x28\0" "1\x0e\x19\x32\0" "1\x0e\x09\x2c\0" "2\x1b\x25\x14\0" "3\x1d\x14\x0b\0" "3\x17\x15\x2c\0" "3\x0a\x2d\x18\0";   /* what where which why who how | when | and so but */
    int st = 1, wh = 0;
    for (int i = 0; i < n;) {
        const int v = p[i++];
        if (v == ESP_PH_DOT || v == ESP_PH_QUEST || v == ESP_PH_EXCL) { if (v == ESP_PH_QUEST && wh) p[i - 1] = ESP_PH_DOT; st = 1; wh = 0; }
        else if (v >= ESP_PH_COMMA && v < ESP_PH_QUEST) { st = 1; wh &= 1; }          /* "When you leave, will you call?" */
        else if (v > ESP_PH_QUEST) {
            char w[8]; int k = 0; for (i--; i < n && p[i] > ESP_PH_QUEST; i++) if (p[i] != 48 && p[i] != 49 && k < 7) w[k++] = (char)p[i];
            if (!st) continue;
            w[k] = 0; st = 0;
            for (const char *t = T; *t; t += strlen(t) + 1) {
                const int m = (int)strlen(t + 1), c = *t - '0';
                if (memcmp(w, t + 1, (size_t)m) || !(k == m || (c < 3 && k == m + 1 && w[m] == (w[m - 1] == 24 ? 23 : 28)))) continue;
                if (c == 3) st = 1; else wh = c;
            }
        }
    }
}

COLD int kt_say(const char *text, uint32_t seed, kt_sink out, void *user) {
    /* Besides BOS and EOS, allow two extra IDs to detect overflow.
       G2P can clip just after a space and then strip that space. */
    enum { max_phones = 1023 };
    static uint8_t ids[max_phones + 4];
    int n = esp_g2p_text_to_ids(text, ids, (int)sizeof ids, NULL), a = 1, tot = 0;
    if (n < 3) return -1;
    n--;                                            /* ids[0] and ids[n] are the edge symbols */
    if (!mark(ids[n - 1])) ids[n++] = ESP_PH_DOT;   /* without a mark the last sound runs into noise, so the line gets a full stop */
    if (n - 1 > max_phones) return -1;             /* count the final mark, written or implied */
    questions(ids, n);
    while (a < n) {
        int e = n; uint8_t pc[KT_MAX_TOK];
        if (n - a > KT_MAX_TOK - 2) {               /* split: the last sentence end, else clause mark, else space, that fits */
            e = a + KT_MAX_TOK - 2; int f = 0, c = 0, s = 0;
            for (int i = a + 20; i < e; i++) { if (ids[i] == ESP_PH_DOT || ids[i] == ESP_PH_QUEST || ids[i] == ESP_PH_EXCL) f = i + 1; if (ids[i] >= ESP_PH_COMMA && ids[i] <= ESP_PH_QUEST) c = i + 1; if (ids[i] == ESP_PH_SPACE) s = i + 1; }
            e = f ? f : c ? c : s ? s : e;
        }
        pc[0] = 0; memcpy(pc + 1, ids + a, (size_t)(e - a)); pc[e - a + 1] = 0; const int r = kt_ids(pc, e - a + 2, seed + (uint32_t)a, out, user); if (r < 0) return tot ? tot : r;
        tot += r; a = e; while (a < n && ids[a] == ESP_PH_SPACE) a++;
    }
    return tot;
}

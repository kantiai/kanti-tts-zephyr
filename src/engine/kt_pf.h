/* SPDX-License-Identifier: Apache-2.0
 * Exact single precision floats for a chip without an FPU (ESP32-C3, RV32IMC).
 *
 * pf: one 32-bit word, value = m * 2^(e - 110); m = signed, 24 bits and sign, in the upper 25 bits, normalised (2^23 <= |m| <= 2^24); e = the lower 7 bits.
 * Zero is the word 0. Taking a word apart costs two instructions, an IEEE word costs about nine.
 * Every operation below gives exactly the number that IEEE single precision gives (round to nearest, ties to even), as long as
 * the numbers stay between 2^-87 and 2^41. Smaller results become zero. tests/pf_test.c compares them with the computer's own floats. */
#ifndef KT_PF_H
#define KT_PF_H
#include <stdint.h>
typedef int32_t pf;
#define PF_B 110
#define PI static inline __attribute__((always_inline))
#define LIKELY(x) __builtin_expect(!!(x), 1)
#define RARE(x) __builtin_expect(!!(x), 0)
#define PM(a) ((a) & ~127)
#define PE(a) ((a) & 127)
#ifndef PF_CHECK
#define PF_CHECK(e) (void)0
#endif

PI int32_t mulh(int32_t a, int32_t b) { return (int32_t)((int64_t)a * b >> 32); }
PI pf f2p(float f) { union { float f; uint32_t u; } v; v.f = f; const int e = (int)(v.u >> 23 & 255) - 40; if (e < 0) return 0; int32_t m = (int32_t)((v.u & 0x7FFFFF) | 0x800000); if (v.u >> 31) m = -m; return (int32_t)((uint32_t)m << 7) | e; }
PI uint32_t p2u(pf a) {                  /* the IEEE word */
    if (!a) return 0;
    int32_t m = a >> 7; int e = PE(a) + 40; uint32_t s = 0; if (m < 0) { m = -m; s = 0x80000000u; } if (m >> 24) { m >>= 1; e++; } return s | (uint32_t)e << 23 | (uint32_t)(m & 0x7FFFFF);
}
PI pf u2p(uint32_t u) { union { float f; uint32_t u; } v; v.u = u; return f2p(v.f); }
PI float p2f(pf a) { union { float f; uint32_t u; } v; v.u = p2u(a); return v.f; }

/* s * 2^(e - 116) to a pf; |s| < 2^31. Bits below the lowest one that decides the rounding may be a sticky one. */
static __attribute__((noinline)) pf pf_low(int32_t s, int e) {      /* the sum lost leading bits */
    if (!s) return 0;
    while ((uint32_t)(s ^ (s >> 31)) < 1u << 29) { s = (int32_t)((uint32_t)s << 1); e--; }
    int32_t r = (s + 31 + (s >> 6 & 1)) & ~63; r = (int32_t)((uint32_t)r << 1); if (RARE((r ^ s) < 0)) { r = 0x40000000; e++; }
    PF_CHECK(e); return e < 0 ? 0 : r | e;
}
PI pf fin(int32_t s, int e) {
    const uint32_t u = (uint32_t)(s ^ (s >> 31));
    if (u >> 30) { const int32_t r = (int32_t)((uint32_t)s + 63u + (uint32_t)(s >> 7 & 1)) & ~127; if (RARE((r ^ s) < 0)) return 0x40000000 | (e + 2); return r | (e + 1); }
    if (LIKELY(u >> 29)) { const int32_t r = (int32_t)((uint32_t)((s + 31 + (s >> 6 & 1)) & ~63) << 1); if (RARE((r ^ s) < 0)) return 0x40000000 | (e + 1); return r | e; }
    return pf_low(s, e);
}
PI int32_t shr(int32_t x, int d) {      /* x >> d; a lost bit leaves a trace in bit 0 */
    if (LIKELY(d <= 6)) return x >> d;
    if (d > 31) d = 31;
    const int32_t t = x >> d; return t | ((int32_t)((uint32_t)t << d) != x);
}
#define ALIGN2(a, b, A, B, E) int32_t A = PM(a) >> 1, B = PM(b) >> 1; int E = PE(a); { const int d_ = E - PE(b); if (d_ >= 0) B = shr(B, d_); else { E -= d_; A = shr(A, -d_); } }
PI pf padd(pf a, pf b) { ALIGN2(a, b, A, B, e) return fin(A + B, e); }
PI pf psub(pf a, pf b) { ALIGN2(a, b, A, B, e) return fin(A - B, e); }
PI pf pneg(pf a) { return (int32_t)(0u - (uint32_t)PM(a)) == INT32_MIN ? (int32_t)(0x40000000 | (PE(a) + 1)) : a ? (int32_t)(0u - (uint32_t)PM(a)) | PE(a) : 0; }
/* the product of two numbers taken apart: ma, mb = PM(), e = ea + eb - 86 */
PI pf pmul_(int32_t ma, int32_t mb, int e) {
    const int32_t h = mulh(ma, mb); const uint32_t u = (uint32_t)(h ^ (h >> 31));
    if (u >> 29) { int32_t r = h + 32; if (RARE((h & 63) == 32) && (r & 64) && (uint32_t)ma * (uint32_t)mb == 0) r -= 64; PF_CHECK(e); if (RARE(e < 0)) return 0; r = (int32_t)((uint32_t)(r & ~63) << 1); if (RARE((r ^ h) < 0)) return 0x40000000 | (e + 1); return r | e; }
    if (!h) return 0;
    e--; PF_CHECK(e); if (RARE(e < 0)) return 0;
    int32_t r = h + 16; if (RARE((h & 31) == 16) && (r & 32) && (uint32_t)ma * (uint32_t)mb == 0) r -= 32;
    r = (int32_t)((uint32_t)(r & ~31) << 2); if (RARE((r ^ h) < 0)) return 0x40000000 | (e + 1); return r | e;
}
PI pf pmul(pf a, pf b) { return pmul_(PM(a), PM(b), PE(a) + PE(b) - 86); }
PI pf pscale(pf a, int k) { if (!a) return 0; PF_CHECK(PE(a) + k); if (RARE(PE(a) + k < 0)) return 0; return a + k; }       /* a * 2^k */

PI int p2i(pf a) {                      /* nearest whole number, ties to even; |a| < 2^22 */
    const int k = 117 - PE(a); if (k > 32) return 0; if (k < 1) return (int32_t)((uint32_t)PM(a) << -k);
    const int32_t m = PM(a) >> 1; const int j = k - 1; if (!j) return m;           /* m / 2^j */
    if (j == 31) return 0;
    const int32_t h = (int32_t)1 << (j - 1); return (int32_t)(m + h - 1 + (m >> j & 1)) >> j;
}
/* whole numbers, |n| < 2^24, exact */
extern const uint8_t kt_clz8[256];
PI pf i2p(int32_t n) {
    if (!n) return 0;
    const uint32_t u = (uint32_t)(n < 0 ? -n : n); const int k = u >> 16 ? kt_clz8[u >> 16] : u >> 8 ? 8 + kt_clz8[u >> 8] : 16 + kt_clz8[u];      /* leading zeros in 24 bits */
    return (int32_t)((uint32_t)n << (k + 7)) | (PF_B - k);
}
/* The same numbers taken apart, for long sums in registers: value = a * 2^(e - 115), 2^28 <= |a| <= 2^29, the lower 5 bits are zero; zero has a very small e.
 * Nothing can overflow here, so the checks of the packed form fall away. Put a result back with pack(). */
typedef struct { int32_t a; int e; } uf;
#define U0 ((uf){0, -9999})
PI uf unp(pf w) { return (uf){(w >> 2) & ~31, PE(w)}; }
PI pf pack(uf x) { int32_t a = x.a; int e = x.e; if (RARE(a == 1 << 29)) { a = 1 << 28; e++; } PF_CHECK(a ? e : 0); if (RARE(e < 0)) return 0; return (int32_t)((uint32_t)a << 2) | e; }
static __attribute__((noinline)) uf ulow(int32_t s, int e) {
    if (!s) return U0;
    while ((uint32_t)(s ^ (s >> 31)) < 1u << 28) { s = (int32_t)((uint32_t)s << 1); e--; }
    int32_t r = s + 16; if ((s & 31) == 16 && (r & 32)) r -= 32; return (uf){r & ~31, e};
}
PI uf ufin(int32_t s, int e) {          /* s * 2^(e - 115), |s| <= 2^30 */
    const uint32_t u = (uint32_t)(s ^ (s >> 31));
    if (u >> 29) { int32_t r = s + 32; if (RARE((s & 63) == 32) && (r & 64)) r -= 64; return (uf){(r & ~63) >> 1, e + 1}; }
    if (LIKELY(u >> 28)) { int32_t r = s + 16; if (RARE((s & 31) == 16) && (r & 32)) r -= 32; return (uf){r & ~31, e}; }
    return ulow(s, e);
}
static __attribute__((noinline)) int32_t ushr_(int32_t x, int d) { if (d > 31) d = 31; const int32_t t = x >> d; return t | ((int32_t)((uint32_t)t << d) != x); }
PI int32_t ushr(int32_t x, int d) { return LIKELY(d <= 5) ? x >> d : ushr_(x, d); }
#define UALIGN(x, y, A, B, E) int32_t A = (x).a, B = (y).a; int E = (x).e; { const int d_ = E - (y).e; if (d_ >= 0) B = ushr(B, d_); else { E -= d_; A = ushr(A, -d_); } }
PI uf uadd(uf x, uf y) { UALIGN(x, y, A, B, e) return ufin(A + B, e); }
PI uf usub(uf x, uf y) { UALIGN(x, y, A, B, e) return ufin(A - B, e); }
PI void usd(uf x, uf y, uf *s, uf *d) { UALIGN(x, y, A, B, e) *s = ufin(A + B, e); *d = ufin(A - B, e); }
/* ma, mb: PM() of packed numbers, e = ea + eb - 86 */
PI uf umul_(int32_t ma, int32_t mb, int e) {
    const int32_t h = mulh(ma, mb); const uint32_t u = (uint32_t)(h ^ (h >> 31));
    if (u >> 29) { int32_t r = h + 32; if (RARE((h & 63) == 32) && (r & 64) && (uint32_t)ma * (uint32_t)mb == 0) r -= 64; return (uf){(r & ~63) >> 1, e}; }
    int32_t r = h + 16; if (RARE((h & 31) == 16) && (r & 32) && (uint32_t)ma * (uint32_t)mb == 0) r -= 32;
    if (!h) return U0;
    return (uf){r & ~31, e - 1};
}
PI uf umul(pf a, pf b) { return umul_(PM(a), PM(b), PE(a) + PE(b) - 86); }
PI uf uscale(uf x, int k) { x.e += k; return x; }
PI uf ui2(int32_t n) { return unp(i2p(n)); }

PI pf pabs(pf a) { return a < 0 ? pneg(a) : a; }
PI uint32_t pkey(pf a) { const int32_t s = a >> 31; const int32_t m = a >> 7; return ((uint32_t)PE(a) << 23) + (uint32_t)((m ^ s) - s); }      /* orders |a|; equal numbers give equal keys */
PI pf key2p(uint32_t k) { return k ? (int32_t)(((k - 0x800000) & 0x7FFFFF) | 0x800000) << 7 | (int32_t)((k - 0x800000) >> 23) : 0; }
PI int pless(pf a, pf b) { return psub(a, b) < 0; }
#endif

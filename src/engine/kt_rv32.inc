/* SPDX-License-Identifier: Apache-2.0
 * Opt-in 32-bit RISC-V fast matrix kernel for -DKT_RV32_FAST (Pico 2 Hazard3
 * RV32IMAC+Zba+Zbb+Zbs+Zbkb, ESP32-P4 plain C, and ESP32-C3 RV32IMC).
 * Pure portable C99 plus documented RISC-V Zbb `clz` override for soft-float
 * libgcc __clzsi2 when targeting Hazard3.
 *
 * For 3-bit (|w| <= 4) and 4-bit (|w| <= 8) weight layers, packs two quantized
 * input frames (x0, x1 in [-127, 127]) into one signed 32-bit word:
 *   p = (int32_t)x0 + ((int32_t)((uint32_t)x1 << 16))
 * Over a 16-element block, |sum(w * x0)| <= 16 * 8 * 127 = 16256 < 32768, so
 * one 32-bit multiply w * p produces two exact 16-bit products in parallel,
 * extracted with exact borrow recovery:
 *   lo = (int16_t)s;  hi = (s - lo) >> 16;
 * 2-row x 4-frame inner loop reuses each packed input load across 2 rows and
 * 4 frames (8 MACs per 4 loads), exploiting RISC-V's 31 general-purpose registers.
 * Exact int32 sums, bit-identical to dot8(). */

#ifdef KT_RV32_FAST

#if defined(__riscv) && defined(__riscv_zbb) && !defined(__riscv_flen)
/* Override generic rv32imac libgcc software __clzsi2 with Hazard3 single-cycle Zbb clz. */
int __clzsi2(unsigned int x) {
    unsigned int r;
    __asm__("clz %0, %1" : "=r"(r) : "r"(x));
    return (int)r;
}
#endif

/* 2 weight rows x 4 frames (packed as p01, p23), c blocks of 16 elements, |w| <= 8.
 * out[0..3] = row 0 frames 0..3; out[4..7] = row 1 frames 0..3. */
static void kt_rv32_dot2x4(const int8_t *w0, const int8_t *w1,
                           const int32_t *p01, const int32_t *p23,
                           int c, int32_t out[8]) {
    int32_t a00 = 0, a01 = 0, a02 = 0, a03 = 0;
    int32_t a10 = 0, a11 = 0, a12 = 0, a13 = 0;
    for (; c > 0; c--) {
        int32_t s0_01 = 0, s0_23 = 0, s1_01 = 0, s1_23 = 0;
        for (int k = 0; k < 16; k += 4) {
            const int32_t u0 = p01[0], u1 = p01[1], u2 = p01[2], u3 = p01[3];
            const int32_t v0 = p23[0], v1 = p23[1], v2 = p23[2], v3 = p23[3];
            int32_t r0 = w0[0], r1 = w0[1], r2 = w0[2], r3 = w0[3];
            s0_01 += r0 * u0 + r1 * u1 + r2 * u2 + r3 * u3;
            s0_23 += r0 * v0 + r1 * v1 + r2 * v2 + r3 * v3;
            r0 = w1[0]; r1 = w1[1]; r2 = w1[2]; r3 = w1[3];
            s1_01 += r0 * u0 + r1 * u1 + r2 * u2 + r3 * u3;
            s1_23 += r0 * v0 + r1 * v1 + r2 * v2 + r3 * v3;
            w0 += 4; w1 += 4; p01 += 4; p23 += 4;
        }
        int32_t t;
        t = (int16_t)s0_01; a00 += t; a01 += (s0_01 - t) >> 16;
        t = (int16_t)s0_23; a02 += t; a03 += (s0_23 - t) >> 16;
        t = (int16_t)s1_01; a10 += t; a11 += (s1_01 - t) >> 16;
        t = (int16_t)s1_23; a12 += t; a13 += (s1_23 - t) >> 16;
    }
    out[0] = a00; out[1] = a01; out[2] = a02; out[3] = a03;
    out[4] = a10; out[5] = a11; out[6] = a12; out[7] = a13;
}

/* 1 weight row x 4 frames (packed as p01, p23), c blocks of 16 elements, |w| <= 8. */
static void kt_rv32_dot1x4(const int8_t *w, const int32_t *p01, const int32_t *p23,
                           int c, int32_t out[4]) {
    int32_t a0 = 0, a1 = 0, a2 = 0, a3 = 0;
    for (; c > 0; c--) {
        int32_t s01 = 0, s23 = 0;
        for (int k = 0; k < 16; k += 4) {
            const int32_t w0 = w[0], w1 = w[1], w2 = w[2], w3 = w[3];
            s01 += w0 * p01[0] + w1 * p01[1] + w2 * p01[2] + w3 * p01[3];
            s23 += w0 * p23[0] + w1 * p23[1] + w2 * p23[2] + w3 * p23[3];
            w += 4; p01 += 4; p23 += 4;
        }
        const int32_t t0 = (int16_t)s01; a0 += t0; a1 += (s01 - t0) >> 16;
        const int32_t t2 = (int16_t)s23; a2 += t2; a3 += (s23 - t2) >> 16;
    }
    out[0] = a0; out[1] = a1; out[2] = a2; out[3] = a3;
}

/* 2 weight rows x 2 frames (packed as p01), c blocks of 16 elements, |w| <= 8. */
static void kt_rv32_dot2x2(const int8_t *w0, const int8_t *w1,
                           const int32_t *p01, int c, int32_t out[4]) {
    int32_t a00 = 0, a01 = 0, a10 = 0, a11 = 0;
    for (; c > 0; c--) {
        int32_t s0 = 0, s1 = 0;
        for (int k = 0; k < 16; k += 4) {
            const int32_t u0 = p01[0], u1 = p01[1], u2 = p01[2], u3 = p01[3];
            s0 += w0[0] * u0 + w0[1] * u1 + w0[2] * u2 + w0[3] * u3;
            s1 += w1[0] * u0 + w1[1] * u1 + w1[2] * u2 + w1[3] * u3;
            w0 += 4; w1 += 4; p01 += 4;
        }
        int32_t t;
        t = (int16_t)s0; a00 += t; a01 += (s0 - t) >> 16;
        t = (int16_t)s1; a10 += t; a11 += (s1 - t) >> 16;
    }
    out[0] = a00; out[1] = a01; out[2] = a10; out[3] = a11;
}

/* 1 weight row x 2 frames (packed as p01), c blocks of 16 elements, |w| <= 8. */
static void kt_rv32_dot1x2(const int8_t *w, const int32_t *p01, int c, int32_t out[2]) {
    int32_t a0 = 0, a1 = 0;
    for (; c > 0; c--) {
        int32_t s01 = 0;
        for (int k = 0; k < 16; k += 4) {
            s01 += w[0] * p01[0] + w[1] * p01[1] + w[2] * p01[2] + w[3] * p01[3];
            w += 4; p01 += 4;
        }
        const int32_t t0 = (int16_t)s01; a0 += t0; a1 += (s01 - t0) >> 16;
    }
    out[0] = a0; out[1] = a1;
}

/* Pack J frames of int8 K->xq in-place into (J/2) packed int32 pairs + optional odd int8 tail.
 * Caller guarantees (J / 2) * st * 4 + (J & 1) * st <= sizeof(K->xq). */
static void kt_rv32_pack_xq(int8_t *xq, int J, int st) {
    int pairs = J >> 1;
    if (J & 1) {
        memmove(xq + (size_t)pairs * 4u * (size_t)st, xq + (size_t)(2 * pairs) * (size_t)st, (size_t)st);
    }
    for (int k = pairs - 1; k >= 0; k--) {
        int8_t x0b[EMAX], x1b[EMAX];
        memcpy(x0b, xq + (size_t)(2 * k) * (size_t)st, (size_t)st);
        memcpy(x1b, xq + (size_t)(2 * k + 1) * (size_t)st, (size_t)st);
        int32_t *dst = (int32_t *)(void *)(xq + (size_t)k * 4u * (size_t)st);
        for (int i = 0; i < st; i++)
            dst[i] = (int32_t)x0b[i] + (int32_t)x1b[i] * 65536;
    }
}

#define KT_HAVE_RV32_FAST 1
#endif

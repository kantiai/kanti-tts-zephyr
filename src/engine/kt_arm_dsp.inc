/* SPDX-License-Identifier: Apache-2.0
 * Opt-in ARMv7E-M / ARMv8-M DSP kernels (Cortex-M7, Cortex-M33) for -DKT_ARM_DSP.
 * Uses only documented ARMv7-M (ARM DDI 0403) / ARMv8-M (ARM DDI 0553) DSP instructions:
 *   - SXTB16 Rd, Rm {, ROR #8} : extract two signed bytes into 16-bit halfwords
 *   - LDRD   Rt, Rt2, [Rn], #8 : dual 32-bit post-indexed load
 *   - SMLAD  Rd, Rn, Rm, Ra    : dual signed 16x16 multiply-accumulate into 32-bit
 * Falls back to plain C when DSP instructions are unavailable.
 * Exact int32 sums, bit-identical to plain C dot8() in engine/kt.c. */

#if defined(__arm__) && (defined(__ARM_FEATURE_DSP) || defined(__ARM_ARCH_7EM__) || defined(__ARM_ARCH_8M_MAIN__))

static inline uint32_t kt_arm_sxtb16(uint32_t v) {
    uint32_t r;
    __asm__("sxtb16 %0, %1" : "=r"(r) : "r"(v));
    return r;
}

static inline uint32_t kt_arm_sxtb16_r8(uint32_t v) {
    uint32_t r;
    __asm__("sxtb16 %0, %1, ror #8" : "=r"(r) : "r"(v));
    return r;
}

static inline int32_t kt_arm_smlad(uint32_t a, uint32_t b, int32_t acc) {
    int32_t r;
    __asm__("smlad %0, %1, %2, %3" : "=r"(r) : "r"(a), "r"(b), "r"(acc));
    return r;
}

/* 1 row x 1 frame: c * 16 int8 pairs (both 4-byte aligned). */
static inline int32_t dot8(const int8_t *w, const int8_t *x, int c) {
    const uint32_t *w32 = (const uint32_t *)(const void *)w;
    const uint32_t *x32 = (const uint32_t *)(const void *)x;
    int32_t acc = 0;
    for (int n = c << 2; n > 0; n--) {
        const uint32_t wv = *w32++, xv = *x32++;
        acc = kt_arm_smlad(kt_arm_sxtb16(wv),    kt_arm_sxtb16(xv),    acc);
        acc = kt_arm_smlad(kt_arm_sxtb16_r8(wv), kt_arm_sxtb16_r8(xv), acc);
    }
    return acc;
}

/* 1 weight row x 4 pre-expanded int16 input frames (each 4 elements = 2 uint32 words:
 * {x[0],x[2]} and {x[1],x[3]}). Unrolled x2 (8 weight bytes = 32 MACs per loop iteration,
 * 32 instructions = 1.000 insn/MAC, zero register spills). c >= 1 blocks of 16 elements. */
#define KT_ARM_STEP4 \
    "  ldr    r12, [%[w]], #4\n" \
    "  sxtb16 r10, r12\n" \
    "  sxtb16 r11, r12, ror #8\n" \
    "  ldrd   r12, lr, [%[x0]], #8\n" \
    "  smlad  %[a0], r10, r12, %[a0]\n" \
    "  smlad  %[a0], r11, lr,  %[a0]\n" \
    "  ldrd   r12, lr, [%[x1]], #8\n" \
    "  smlad  %[a1], r10, r12, %[a1]\n" \
    "  smlad  %[a1], r11, lr,  %[a1]\n" \
    "  ldrd   r12, lr, [%[x2]], #8\n" \
    "  smlad  %[a2], r10, r12, %[a2]\n" \
    "  smlad  %[a2], r11, lr,  %[a2]\n" \
    "  ldrd   r12, lr, [%[x3]], #8\n" \
    "  smlad  %[a3], r10, r12, %[a3]\n" \
    "  smlad  %[a3], r11, lr,  %[a3]\n"

static __attribute__((noinline)) void kt_arm_dot1x4_i16(const int8_t *w,
                              const uint32_t *x0, const uint32_t *x1,
                              const uint32_t *x2, const uint32_t *x3,
                              int c, int32_t out[4]) {
    register const int8_t *rw __asm__("r0") = w;
    register const uint32_t *rx0 __asm__("r1") = x0;
    register const uint32_t *rx1 __asm__("r2") = x1;
    register const uint32_t *rx2 __asm__("r3") = x2;
    register const uint32_t *rx3 __asm__("r4") = x3;
    register int cnt __asm__("r5") = c << 1;
    register int32_t ra0 __asm__("r6") = 0;
    register int32_t ra1 __asm__("r7") = 0;
    register int32_t ra2 __asm__("r8") = 0;
    register int32_t ra3 __asm__("r9") = 0;
    __asm__ volatile(
        "1:\n"
        KT_ARM_STEP4
        KT_ARM_STEP4
        "  subs   %[cnt], %[cnt], #1\n"
        "  bne    1b\n"
        : [w] "+r"(rw), [x0] "+r"(rx0), [x1] "+r"(rx1), [x2] "+r"(rx2), [x3] "+r"(rx3),
          [cnt] "+r"(cnt), [a0] "+r"(ra0), [a1] "+r"(ra1), [a2] "+r"(ra2), [a3] "+r"(ra3)
        :
        : "r10", "r11", "r12", "lr", "cc", "memory"
    );
    out[0] = ra0; out[1] = ra1; out[2] = ra2; out[3] = ra3;
}
#undef KT_ARM_STEP4

/* 1 weight row x 2 pre-expanded int16 input frames (BH, BN, BP and tails).
 * Unrolled x2 (16 MACs in 20 instructions = 1.25 insns/MAC). */
#define KT_ARM_STEP2 \
    "  ldr    r12, [%[w]], #4\n" \
    "  sxtb16 r10, r12\n" \
    "  sxtb16 r11, r12, ror #8\n" \
    "  ldrd   r12, lr, [%[x0]], #8\n" \
    "  smlad  %[a0], r10, r12, %[a0]\n" \
    "  smlad  %[a0], r11, lr,  %[a0]\n" \
    "  ldrd   r12, lr, [%[x1]], #8\n" \
    "  smlad  %[a1], r10, r12, %[a1]\n" \
    "  smlad  %[a1], r11, lr,  %[a1]\n"

static __attribute__((noinline)) void kt_arm_dot1x2_i16(const int8_t *w,
                              const uint32_t *x0, const uint32_t *x1,
                              int c, int32_t out[2]) {
    register const int8_t *rw __asm__("r0") = w;
    register const uint32_t *rx0 __asm__("r1") = x0;
    register const uint32_t *rx1 __asm__("r2") = x1;
    register int cnt __asm__("r3") = c << 1;
    register int32_t ra0 __asm__("r4") = 0;
    register int32_t ra1 __asm__("r5") = 0;
    __asm__ volatile(
        "1:\n"
        KT_ARM_STEP2
        KT_ARM_STEP2
        "  subs   %[cnt], %[cnt], #1\n"
        "  bne    1b\n"
        : [w] "+r"(rw), [x0] "+r"(rx0), [x1] "+r"(rx1),
          [cnt] "+r"(cnt), [a0] "+r"(ra0), [a1] "+r"(ra1)
        :
        : "r10", "r11", "r12", "lr", "cc", "memory"
    );
    out[0] = ra0; out[1] = ra1;
}
#undef KT_ARM_STEP2

/* 1 weight row x 1 pre-expanded int16 input frame. */
static inline int32_t kt_arm_dot1x1_i16(const int8_t *w, const uint32_t *x0, int c) {
    const uint32_t *pw = (const uint32_t *)(const void *)w;
    int32_t a0 = 0;
    for (int n = c << 2; n > 0; n--) {
        const uint32_t wv = *pw++;
        a0 = kt_arm_smlad(kt_arm_sxtb16(wv),    x0[0], a0);
        a0 = kt_arm_smlad(kt_arm_sxtb16_r8(wv), x0[1], a0);
        x0 += 2;
    }
    return a0;
}

/* Expand J frames of int8 K->xq in-place (back to front) into {x0,x2}, {x1,x3} uint32 pairs.
 * Caller guarantees J * st * 2 <= sizeof(K->xq). */
static void kt_arm_expand_xq(int8_t *xq, int J, int st) {
    const uint32_t *src = (const uint32_t *)(const void *)xq;
    uint32_t *dst = (uint32_t *)(void *)xq;
    const int nwords = (J * st) >> 2;
    for (int i = nwords - 1; i >= 0; i--) {
        const uint32_t v = src[i];
        dst[2 * i]     = kt_arm_sxtb16(v);
        dst[2 * i + 1] = kt_arm_sxtb16_r8(v);
    }
}

#define KT_HAVE_ARM_DSP 1
#else
/* Plain C fallback when compiled with -DKT_ARM_DSP on a non-DSP core. */
static inline int32_t dot8(const int8_t *w, const int8_t *x, int c) {
    int32_t a = 0;
    for (int i = 0; i < 16 * c; i++) a += (int32_t)w[i] * x[i];
    return a;
}
#endif

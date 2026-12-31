/* SPDX-License-Identifier: Apache-2.0
 * The busiest float loops of kt_c3.c for RV32IMC (ESP32-C3), by hand: the same steps in the same order as the C version beside them (used on computers), so the same bits.
 *
 * A number in registers is a pair m, e (the uf of kt_pf.h): m * 2^(e - 115), 2^28 <= |m| <= 2^29, lower 5 bits zero; zero has e = -9999.
 * All through this file: a3 = 2^28, a4 = 2^29, a5 = 2^30. The rare ways out stand in subsection 1, behind the function. */
#ifdef __riscv
    .option rvc
    .option norelax
    .section .iram1.kanti_rv, "ax", @progbits

/* a packed number -> pair for a product (24 bits at the top) or for a sum */
.macro GETP m, e, off, p
    lw \m, \off(\p)
    andi \e, \m, 127
    sub \m, \m, \e
.endm
.macro GETU m, e, off, p
    GETP \m, \e, \off, \p
    srai \m, \m, 2
.endm
/* pair -> packed word in m */
.macro PACK m, e
    beq \m, a4, 91f
90: bltz \e, 92f
    slli \m, \m, 2
93: or \m, \m, \e
    .subsection 1
91: mv \m, a3
    addi \e, \e, 1
    j 90b
92: li \m, 0
    li \e, 0
    j 93b
    .previous
.endm
/* r = a * w; a: 24 bits at the top; w: the same, halved, its exponent less 86; r is neither a nor w */
.macro UMUL rm, re, am, ae, wm, we, u, op=mulh
    \op \rm, \am, \wm
    add \re, \ae, \we
    add \u, \rm, a3
    bgeu \u, a4, 1f
    slli \rm, \rm, 1
    beqz \rm, 3f
    addi \re, \re, -1
1:  addi \rm, \rm, 16
    andi \u, \rm, 31
    beqz \u, 4f
2:  andi \rm, \rm, -32
9:
    .subsection 1
3:  li \re, -9999
    j 9b
4:  mul \u, \am, \wm
    bnez \u, 2b
    andi \u, \rm, 32
    sub \rm, \rm, \u
    j 9b
    .previous
.endm
/* a sum s of two aligned numbers, |s| <= 2^30: normalise and round, ties to even */
.macro FIN s, e, u
    add \u, \s, a4
    bltu \u, a5, 1f
    srli \u, \s, 6
    andi \u, \u, 1
    add \s, \s, \u
    addi \s, \s, 31
    andi \s, \s, -64
    srai \s, \s, 1
    addi \e, \e, 1
    j 9f
1:  add \u, \s, a3
    bltu \u, a4, 3f
2:  srli \u, \s, 5
    andi \u, \u, 1
    add \s, \s, \u
    addi \s, \s, 15
    andi \s, \s, -32
9:
    .subsection 1
3:  beqz \s, 5f
4:  slli \s, \s, 1
    addi \e, \e, -1
    add \u, \s, a3
    bltu \u, a4, 4b
    j 2b
5:  li \e, -9999
    j 9b
    .previous
.endm
/* the smaller one of x, y moves down to the exponent of the larger, which ends up in xe; a lost bit leaves a trace in bit 0 */
.macro ALIGN xm, xe, ym, ye, u, v
    sub \u, \xe, \ye
    bltz \u, 1f
    sltiu \v, \u, 6
    beqz \v, 4f
    sra \ym, \ym, \u
    j 9f
1:  neg \u, \u
    sltiu \v, \u, 6
    beqz \v, 5f
    sra \xm, \xm, \u
2:  mv \xe, \ye
9:
    .subsection 1
4:  sltiu \v, \u, 32
    bnez \v, 6f
    li \u, 31
6:  sra \v, \ym, \u
    sll \u, \v, \u
    xor \u, \u, \ym
    snez \u, \u
    or \ym, \v, \u
    j 9b
5:  sltiu \v, \u, 32
    bnez \v, 7f
    li \u, 31
7:  sra \v, \xm, \u
    sll \u, \v, \u
    xor \u, \u, \xm
    snez \u, \u
    or \xm, \v, \u
    j 2b
    .previous
.endm
.macro UADD xm, xe, ym, ye, u, v        /* x = x + y */
    ALIGN \xm, \xe, \ym, \ye, \u, \v
    add \xm, \xm, \ym
    FIN \xm, \xe, \u
.endm
.macro USUB xm, xe, ym, ye, u, v        /* x = x - y */
    ALIGN \xm, \xe, \ym, \ye, \u, \v
    sub \xm, \xm, \ym
    FIN \xm, \xe, \u
.endm
.macro USD xm, xe, ym, ye, dm, v        /* x = x + y; (dm, ye) = x - y; ym is free after it */
    ALIGN \xm, \xe, \ym, \ye, \dm, \v
    sub \dm, \xm, \ym
    add \xm, \xm, \ym
    mv \ye, \xe
    FIN \xm, \xe, \v
    FIN \dm, \ye, \v
.endm

/* (xr + i xi) * (c - i s) with x at 0(a0), 0(a1) and c, s on the stack -> (rm, re), (im, ie) */
.macro TURN rm, re, im, ie, tw
    lw s0, 0(a0)
    lw s2, 0(a1)
    andi s1, s0, 127
    andi s3, s2, 127
    sub s0, s0, s1
    sub s2, s2, s3
    lw t0, \tw(sp)
    lw t1, \tw+4(sp)
    UMUL \rm, \re, s0, s1, t0, t1, t4
    UMUL \im, \ie, s2, s3, t0, t1, t4
    lw t0, \tw+8(sp)
    lw t1, \tw+12(sp)
    UMUL t2, t3, s2, s3, t0, t1, t4
    UMUL s2, s3, s0, s1, t0, t1, t4
    UADD \rm, \re, t2, t3, t4, t0
    USUB \im, \ie, s2, s3, t4, t0
.endm
.macro TW off, p                        /* one factor: halved, exponent less 86 */
    lw t0, 0(\p)
    andi t1, t0, 127
    sub t0, t0, t1
    srai t0, t0, 1
    addi t1, t1, -86
    sw t0, \off(sp)
    sw t1, \off+4(sp)
.endm

/* void kt_fft_rv(pf *re, pf *im, const pf *sine): all five steps of the 1024 point transform on digit-reversed input */
    .globl kt_fft_rv
    .type kt_fft_rv, @function
    .balign 4
kt_fft_rv:
    addi sp, sp, -144
    sw ra, 140(sp)
    sw s0, 136(sp)
    sw s1, 132(sp)
    sw s2, 128(sp)
    sw s3, 124(sp)
    sw s4, 120(sp)
    sw s5, 116(sp)
    sw s6, 112(sp)
    sw s7, 108(sp)
    sw s8, 104(sp)
    sw s9, 100(sp)
    sw s10, 96(sp)
    sw s11, 92(sp)
    sw a0, 48(sp)
    sw a1, 52(sp)
    sw a2, 56(sp)
    li a3, 1 << 28
    li a4, 1 << 29
    li a5, 1 << 30
    li t0, 4096
    add t0, t0, a0
    sw t0, 60(sp)                       /* end of re */
    /* step 1: groups of 4 neighbours, no factors */
10: GETU s0, s1, 0, a0
    GETU s4, s5, 8, a0
    USD s0, s1, s4, s5, s2, t0          /* t0r = s0 s1, t1r = s2 s5 */
    GETU s6, s7, 4, a0
    GETU s8, s9, 12, a0
    USD s6, s7, s8, s9, s4, t0          /* t2r = s6 s7, t3r = s4 s9 */
    USD s0, s1, s6, s7, s8, t0
    PACK s0, s1
    PACK s8, s7
    sw s0, 0(a0)
    sw s8, 8(a0)
    GETU s0, s1, 4, a1
    GETU s6, s7, 12, a1
    USD s0, s1, s6, s7, s8, t0          /* t2i = s0 s1, t3i = s8 s7 */
    USD s2, s5, s8, s7, s6, t0          /* t1r + t3i, t1r - t3i */
    PACK s2, s5
    PACK s6, s7
    sw s2, 4(a0)
    sw s6, 12(a0)
    GETU s2, s3, 0, a1
    GETU s6, s7, 8, a1
    USD s2, s3, s6, s7, s8, t0          /* t0i = s2 s3, t1i = s8 s7 */
    USD s2, s3, s0, s1, s6, t0
    PACK s2, s3
    PACK s6, s1
    sw s2, 0(a1)
    sw s6, 8(a1)
    USD s8, s7, s4, s9, s6, t0          /* t1i + t3r, t1i - t3r */
    PACK s8, s7
    PACK s6, s9
    sw s8, 12(a1)
    sw s6, 4(a1)
    addi a0, a0, 16
    addi a1, a1, 16
    lw t0, 60(sp)
    bltu a0, t0, 10b
    /* steps 2 to 5: q = 4, 16, 64, 256 */
    li a2, 16                           /* q in bytes */
    li t0, 256                          /* sine places for one k, in bytes: 4 * 1024 / (4 q) */
20: sw t0, 64(sp)
    sw a2, 68(sp)
    sw zero, 72(sp)                     /* k in bytes */
    sw zero, 76(sp)                     /* sine place of k */
21: lw t2, 56(sp)
    lw t3, 76(sp)
    add t4, t2, t3
    TW 8, t4
    addi t5, t4, 1024
    TW 0, t5
    add t4, t4, t3
    TW 24, t4
    addi t5, t4, 1024
    TW 16, t5
    add t4, t4, t3
    TW 40, t4
    addi t5, t4, 1024
    TW 32, t5
    lw t0, 72(sp)
    lw a0, 48(sp)
    lw a1, 52(sp)
    add a0, a0, t0
    add a1, a1, t0
22: add a0, a0, a2
    add a1, a1, a2
    TURN s8, s9, s10, s11, 0            /* x1 */
    add a0, a0, a2
    add a1, a1, a2
    TURN s4, s5, s6, s7, 16             /* x2 */
    add a0, a0, a2
    add a1, a1, a2
    TURN a6, a7, t5, t6, 32             /* x3 */
    slli t1, a2, 1
    add t0, t1, a2
    sub a0, a0, t0
    sub a1, a1, t0
    USD s8, s9, a6, a7, s2, t0          /* t2r = s8 s9, t3r = s2 a7 */
    USD s10, s11, t5, t6, s3, t0        /* t2i = s10 s11, t3i = s3 t6 */
    GETU s0, s1, 0, a0
    USD s0, s1, s4, s5, t5, t0          /* t0r = s0 s1, t1r = t5 s5 */
    USD s0, s1, s8, s9, s4, t0
    PACK s0, s1
    PACK s4, s9
    sw s0, 0(a0)
    add t2, a0, t1
    sw s4, 0(t2)
    USD t5, s5, s3, t6, s4, t0          /* t1r + t3i, t1r - t3i */
    PACK t5, s5
    PACK s4, t6
    add t2, a0, a2
    sw t5, 0(t2)
    add t2, t2, t1
    sw s4, 0(t2)
    GETU s0, s1, 0, a1
    USD s0, s1, s6, s7, t5, t0          /* t0i = s0 s1, t1i = t5 s7 */
    USD s0, s1, s10, s11, s4, t0
    PACK s0, s1
    PACK s4, s11
    sw s0, 0(a1)
    add t2, a1, t1
    sw s4, 0(t2)
    USD t5, s7, s2, a7, s4, t0          /* t1i + t3r, t1i - t3r */
    PACK t5, s7
    PACK s4, a7
    add t2, a1, a2
    sw s4, 0(t2)
    add t2, t2, t1
    sw t5, 0(t2)
    slli t1, t1, 1
    lw t0, 60(sp)
    add a0, a0, t1
    add a1, a1, t1
    bltu a0, t0, 22b
    lw t0, 72(sp)
    lw t1, 76(sp)
    lw t2, 64(sp)
    addi t0, t0, 4
    add t1, t1, t2
    sw t0, 72(sp)
    sw t1, 76(sp)
    bltu t0, a2, 21b
    slli a2, a2, 2
    srli t0, t2, 2
    li t1, 4096
    bltu a2, t1, 20b
    lw ra, 140(sp)
    lw s0, 136(sp)
    lw s1, 132(sp)
    lw s2, 128(sp)
    lw s3, 124(sp)
    lw s4, 120(sp)
    lw s5, 116(sp)
    lw s6, 112(sp)
    lw s7, 108(sp)
    lw s8, 104(sp)
    lw s9, 100(sp)
    lw s10, 96(sp)
    lw s11, 92(sp)
    addi sp, sp, 144
    ret
    .size kt_fft_rv, .-kt_fft_rv

/* p = p + C for a constant C that is larger than |p|: C = cm * 2^(ce - 115). low: the sum may fall below the power of two under C */
.macro PLUS m, e, cm, ce, low, u, v
    li \u, \ce
    sub \u, \u, \e
    sltiu \v, \u, 6
    beqz \v, 4f
    sra \m, \m, \u
2:  li \u, \cm
    add \m, \m, \u
    li \e, \ce
.if \low
    bgeu \m, a3, 1f
    slli \m, \m, 1
    addi \e, \e, -1
1:
.endif
    srli \u, \m, 5
    andi \u, \u, 1
    add \m, \m, \u
    addi \m, \m, 15
    andi \m, \m, -32
    .subsection 1
4:  sltiu \v, \u, 32
    bnez \v, 6f
    li \u, 31
6:  sra \v, \m, \u
    sll \u, \v, \u
    xor \u, \u, \m
    snez \u, \u
    or \m, \v, \u
    j 2b
    .previous
.endm
/* nearest whole number k of the pair (m, e), ties to even, |k| < 2^22; j: the bits below the point (left there); small: where to go when j > 31, then k = 0 */
.macro NEAR k, m, e, j, u, small
    li \j, 115
    sub \j, \j, \e
    sltiu \u, \j, 32
    beqz \u, \small
    sra \k, \m, \j
    andi \k, \k, 1
    add \k, \k, \m
    addi \j, \j, -1
    li \u, 1
    sll \u, \u, \j
    addi \j, \j, 1
    add \k, \k, \u
    addi \k, \k, -1
    sra \k, \k, \j
.endm

/* f_exp: packed number in t0 -> pair in t0, t1. Changes t0 to t6, a6, a7 */
    .balign 4
kt_exp_rv:
    andi t1, t0, 127
    sub t0, t0, t1
    li t2, 774540992
    li t3, 87 - 86                      /* 1.44269504 */
    UMUL t4, t5, t0, t1, t2, t3, t6
    NEAR a6, t4, t5, t6, a7, 7f
    sll a7, a6, t6
    sub t4, t4, a7                      /* the rest, exact */
1:  add a7, t4, a3
    bgeu a7, a4, 2f
    beqz t4, 8f
    slli t4, t4, 1
    addi t5, t5, -1
    j 1b
7:  li a6, 0
    j 1b
8:  mv t0, a3                           /* a whole power of two */
    addi t1, a6, 87
    ret
2:  slli t4, t4, 1
    li t2, 1488522240
    li t3, 86 - 86                      /* 0.693147182 */
    UMUL t0, t1, t4, t5, t2, t3, t6
    beq t0, a4, .Lexp_top
.Lexp_go:
    slli t0, t0, 2
    addi t1, t1, -86
    li t4, 572662336
    li t5, 80                           /* 0.00833333377 */
    UMUL t2, t3, t4, t5, t0, t1, t6
    PLUS t2, t3, 357913952, 82, 0, t4, t5     /* + 0.0416666679 */
    slli t4, t2, 1
    mv t5, t3
    UMUL t2, t3, t4, t5, t0, t1, t6
    PLUS t2, t3, 357913952, 84, 0, t4, t5     /* + 0.166666672 */
    slli t4, t2, 1
    mv t5, t3
    UMUL t2, t3, t4, t5, t0, t1, t6
    PLUS t2, t3, 268435456, 86, 1, t4, t5     /* + 0.5 */
    slli t4, t2, 1
    mv t5, t3
    UMUL t2, t3, t4, t5, t0, t1, t6
    PLUS t2, t3, 268435456, 87, 1, t4, t5     /* + 1 */
    slli t4, t2, 1
    mv t5, t3
    UMUL t2, t3, t4, t5, t0, t1, t6
    PLUS t2, t3, 268435456, 87, 1, t4, t5     /* + 1 */
    mv t0, t2
    add t1, t3, a6
    ret
.Lexp_top:
    mv t0, a3
    addi t1, t1, 1
    j .Lexp_go

/* s32 of a place p (65536 steps a cycle): t[0] + (t[1] - t[0]) * (p & 63) / 64 with t = sine + 4 * (p >> 6 & 1023) */
.macro SINE m, e, p, tab, x, y, z, w, u, v
    srli \x, \p, 4
    andi \u, \p, 63
    slli \x, \x, 20
    srli \x, \x, 20
    andi \x, \x, -4
    add \x, \x, \tab
    lw \m, 0(\x)
    lw \z, 4(\x)
    andi \e, \m, 127
    andi \w, \z, 127
    sub \m, \m, \e
    sub \z, \z, \w
    srai \m, \m, 2
    srai \z, \z, 2
    beqz \u, 8f
    sw \u, 0(sp)
    mv \x, \m
    mv \y, \e
    USUB \z, \w, \x, \y, \u, \v
    lw \u, 0(sp)
    li \y, 1                           /* (p & 63) / 64, moved up to 24 bits at the top */
    slli \x, \u, 24
7:  srli \u, \x, 30
    bnez \u, 6f
    slli \x, \x, 1
    addi \y, \y, -1
    j 7b
6:  slli \z, \z, 1
    UMUL \u, \v, \z, \w, \x, \y, \p
    mv \z, \u
    mv \w, \v
    UADD \m, \e, \z, \w, \u, \v
8:
.endm

/* void kt_bins_rv(const pf *re, const pf *im, const pf *an, const pf *ah, const pf *ph, pf *yr, pf *yi, const pf *sine): bins() of kt_c3.c; ah = 0: no voiced half */
    .globl kt_bins_rv
    .type kt_bins_rv, @function
    .balign 4
kt_bins_rv:
    addi sp, sp, -96
    sw ra, 92(sp)
    sw s0, 88(sp)
    sw s1, 84(sp)
    sw s2, 80(sp)
    sw s3, 76(sp)
    sw s4, 72(sp)
    sw s5, 68(sp)
    sw s6, 64(sp)
    sw s7, 60(sp)
    sw s8, 56(sp)
    sw s9, 52(sp)
    sw s10, 48(sp)
    sw s11, 44(sp)
    sw a0, 4(sp)
    sw a1, 8(sp)
    sw a2, 12(sp)
    sw a3, 16(sp)
    sw a4, 20(sp)
    sw a5, 24(sp)
    sw a6, 28(sp)
    mv a2, a7
    li a0, 0                            /* 4 * bin */
    li a3, 1 << 28
    li a4, 1 << 29
    li a5, 1 << 30
.Lbin:
    lw t0, 12(sp)
    add t0, t0, a0
    lw t0, 0(t0)
    jal ra, kt_exp_rv
    slli s0, t0, 2                      /* noise gain, all 32 bits without a sign; its exponent also halves */
    addi s1, t1, -87
    neg t2, a0
    slli t2, t2, 20
    srli t2, t2, 20
    lw t0, 4(sp)
    add t3, t0, a0
    add t4, t0, t2
    GETU s2, s3, 0, t3
    GETU s4, s5, 0, t4
    USD s2, s3, s4, s5, s6, t5          /* Ar = s2 s3, Bi = s6 s5 */
    lw t0, 8(sp)
    add t3, t0, a0
    add t4, t0, t2
    GETU s7, s8, 0, t3
    GETU s9, s10, 0, t4
    USD s7, s8, s9, s10, s4, t5         /* Br = s7 s8, Ai = s4 s10 */
    slli s7, s7, 1
    UMUL s9, s11, s7, s8, s0, s1, t4, mulhsu        /* x = s9 s11 */
    slli s6, s6, 1
    UMUL s7, s8, s6, s5, s0, s1, t4, mulhsu         /* y = s7 s8 */
    neg s7, s7
    lw t0, 16(sp)
    beqz t0, .Lput
    add t0, t0, a0
    lw t0, 0(t0)
    jal ra, kt_exp_rv
    slli s0, t0, 2                      /* gain of the voiced half */
    addi s1, t1, -86
    lw t0, 20(sp)
    add t0, t0, a0
    GETP t2, t1, 0, t0
    li t3, 683565248
    li t0, 100 - 86                      /* 10430.3784: 65536 steps a cycle */
    UMUL t4, t5, t2, t1, t3, t0, t6
    NEAR a1, t4, t5, t6, t0, .Lnull
.Lturn:
    mv t0, a1
    SINE s5, s6, t0, a2, t1, t2, t3, t4, t5, t6
    li t1, 16384
    add t0, a1, t1
    SINE a6, a7, t0, a2, t1, t2, t3, t4, t5, t6
    slli s5, s5, 1
    slli a6, a6, 1
    UMUL t0, t1, s5, s6, s0, s1, t4, mulhsu
    UMUL t2, t3, a6, a7, s0, s1, t4, mulhsu
    beq t0, a4, .Lstop
.Lsok:
    beq t2, a4, .Lctop
.Lcok:
    slli s5, t0, 2                      /* sine times gain; the exponent also halves */
    addi s6, t1, -87
    slli a6, t2, 2                      /* cosine times gain */
    addi a7, t3, -87
    slli s2, s2, 1
    slli s4, s4, 1
    UMUL t0, t1, s2, s3, a6, a7, t6
    UMUL t2, t3, s4, s10, s5, s6, t6
    USUB t0, t1, t2, t3, t4, t5
    UADD s9, s11, t0, t1, t4, t5
    UMUL t0, t1, s4, s10, a6, a7, t6
    UMUL t2, t3, s2, s3, s5, s6, t6
    UADD t0, t1, t2, t3, t4, t5
    UADD s7, s8, t0, t1, t4, t5
.Lput:
    PACK s9, s11
    PACK s7, s8
    lw t0, 24(sp)
    lw t1, 28(sp)
    add t0, t0, a0
    add t1, t1, a0
    sw s9, 0(t0)
    sw s7, 0(t1)
    addi a0, a0, 4
    li t0, 2048
    bgeu t0, a0, .Lbin
    lw ra, 92(sp)
    lw s0, 88(sp)
    lw s1, 84(sp)
    lw s2, 80(sp)
    lw s3, 76(sp)
    lw s4, 72(sp)
    lw s5, 68(sp)
    lw s6, 64(sp)
    lw s7, 60(sp)
    lw s8, 56(sp)
    lw s9, 52(sp)
    lw s10, 48(sp)
    lw s11, 44(sp)
    addi sp, sp, 96
    ret
.Lnull:
    li a1, 0
    j .Lturn
.Lstop:
    mv t0, a3
    addi t1, t1, 1
    j .Lsok
.Lctop:
    mv t2, a3
    addi t3, t3, 1
    j .Lcok
    .size kt_bins_rv, .-kt_bins_rv

/* pf kt_exp1_rv(pf x) */
    .globl kt_exp1_rv
    .type kt_exp1_rv, @function
kt_exp1_rv:
    addi sp, sp, -16
    sw ra, 12(sp)
    li a3, 1 << 28
    li a4, 1 << 29
    li a5, 1 << 30
    mv t0, a0
    jal ra, kt_exp_rv
    PACK t0, t1
    mv a0, t0
    lw ra, 12(sp)
    addi sp, sp, 16
    ret
    .size kt_exp1_rv, .-kt_exp1_rv

/* void kt_taps_rv(pf *t, const pf *const *zz, const int8_t *w, const pf *a, int k, int D, const int32_t *tap): taps() of kt_c3.c. tap: the 256 weights packed, exponent less 86 */
    .globl kt_taps_rv
    .type kt_taps_rv, @function
    .balign 4
kt_taps_rv:
    addi sp, sp, -48
    sw s0, 44(sp)
    sw s1, 40(sp)
    sw s2, 36(sp)
    sw s3, 32(sp)
    sw s4, 28(sp)
    sw s5, 24(sp)
    sw s6, 20(sp)
    sw s7, 16(sp)
    sw s8, 12(sp)
    mv s0, a3                           /* a */
    slli s1, a5, 2                      /* 4 D */
    li s2, 0                            /* 4 i */
    slli s3, a4, 2
    add s3, s3, a1                      /* end of zz */
    mv s4, a6                           /* tap */
    li a3, 1 << 28
    li a4, 1 << 29
    li a5, 1 << 30
.macro TAPIN                            /* x in t0 t1 (halved), weight in t2 t3 */
    lw t0, 0(a6)
    lbu t2, 0(a2)
    add t0, t0, s2
    slli t2, t2, 2
    add t2, t2, s4
    lw t0, 0(t0)
    lw t2, 0(t2)
    andi t1, t0, 127
    andi t3, t2, 127
    sub t0, t0, t1
    sub t2, t2, t3
    srai t0, t0, 1
    addi a6, a6, 4
    addi a2, a2, 1
.endm
.Lchan:
    mv a6, a1
    TAPIN
    UMUL s5, s6, t0, t1, t2, t3, t4
.Ltap:
    TAPIN
    UMUL s7, s8, t0, t1, t2, t3, t4
    UADD s5, s6, s7, s8, t4, t5
    bltu a6, s3, .Ltap
    lw t2, 0(s0)
    slli s5, s5, 1
    andi t3, t2, 127
    sub t2, t2, t3
    addi t3, t3, -86
    UMUL t0, t1, s5, s6, t2, t3, t4
    PACK t0, t1
    sw t0, 0(a0)
    addi a0, a0, 4
    addi s0, s0, 4
    addi s2, s2, 4
    bltu s2, s1, .Lchan
    lw s0, 44(sp)
    lw s1, 40(sp)
    lw s2, 36(sp)
    lw s3, 32(sp)
    lw s4, 28(sp)
    lw s5, 24(sp)
    lw s6, 20(sp)
    lw s7, 16(sp)
    lw s8, 12(sp)
    addi sp, sp, 48
    ret
    .size kt_taps_rv, .-kt_taps_rv
#endif

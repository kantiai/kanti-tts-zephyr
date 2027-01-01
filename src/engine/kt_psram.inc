/* SPDX-License-Identifier: Apache-2.0
 * Opt-in PSRAM unpacked tables and weights for chips with spare external RAM
 * (ESP32-S3 with 2/8 MB PSRAM, ESP32-P4 with 32 MB PSRAM).
 *
 *   -DKT_PSRAM_UNPACK : unpack all int8 weights (~534 KB) plus float scales,
 *                       biases, pass gains and vocoder tables (~76 KB) into
 *                       KT_RAM_ATTR once at kt_init().
 *   -DKT_PSRAM_TABLES : unpack only the float scales, biases, pass gains and
 *                       vocoder tables (~76 KB) into KT_RAM_ATTR; keep 3-bit
 *                       and 4-bit weights packed to save PSRAM bandwidth.
 *
 * Produces bit-identical samples to the default engine (50/50 sentences). */

#if defined(KT_PSRAM_UNPACK) || defined(KT_PSRAM_TABLES)

typedef struct {
    const kt_lin *src;
#ifdef KT_PSRAM_UNPACK
    int8_t *w;
#endif
    float *sc;
    float *bi;
} kt_ps_lin;

typedef struct {
    const kt_pass *src;
    float *ts, *g, *bi, *re;
} kt_ps_pass;

#ifdef KT_PSRAM_UNPACK
static int8_t  kp_w_pool[534000]  KT_RAM_ATTR __attribute__((aligned(16)));
static uint32_t kp_w_used;
#endif
static float   kp_f_pool[14080]   KT_RAM_ATTR __attribute__((aligned(16)));
static uint32_t kp_f_used;

#define KP_CHECK(ok) do { if (!(ok)) __builtin_trap(); } while (0)
#define KP_COUNT(a) (uint32_t)(sizeof(a) / sizeof((a)[0]))

static kt_ps_lin  kp_lins[16];
static int        kp_nlin;
static kt_ps_pass kp_passes[16];
static int        kp_npass;

static float kp_bscale[KT_NC] KT_RAM_ATTR;
static float kp_meanH[NB]     KT_RAM_ATTR;
static float kp_meanN[NB]     KT_RAM_ATTR;
static float kp_pha[NB]       KT_RAM_ATTR;
static float kp_phb[NB]       KT_RAM_ATTR;

static void kp_reg_lin(const kt_lin *l) {
    const int st = P16(l->in);
    KP_CHECK((uint32_t)kp_nlin < KP_COUNT(kp_lins));
    kt_ps_lin *dst = &kp_lins[kp_nlin++];
    dst->src = l;
    KP_CHECK(kp_f_used + (uint32_t)l->out <= KP_COUNT(kp_f_pool));
    dst->sc = kp_f_pool + kp_f_used; kp_f_used += (uint32_t)l->out;
    if (l->bs != 0.0f) {
        KP_CHECK(kp_f_used + (uint32_t)l->out <= KP_COUNT(kp_f_pool));
        dst->bi = kp_f_pool + kp_f_used; kp_f_used += (uint32_t)l->out;
    } else {
        dst->bi = NULL;
    }
    for (int o = 0; o < l->out; o++) {
        dst->sc[o] = l->s == 0xFFFF ? l->ss : scale(l->s, o) * l->ss;
        if (dst->bi) dst->bi[o] = (float)(int8_t)kt_ram[l->b + o] * l->bs;
    }
#ifdef KT_PSRAM_UNPACK
    kp_w_used = (kp_w_used + 15u) & ~15u;
    const uint32_t bytes = (uint32_t)l->out * (uint32_t)st;
    KP_CHECK(kp_w_used + bytes + 16u <= KP_COUNT(kp_w_pool));
    dst->w = kp_w_pool + kp_w_used;
    kp_w_used += bytes + 16u; /* +16 pad for KT_PIE dot8 post-increment load */
    const uint8_t *w = kt_ram + l->w;
    if (l->bits == 8) {
        memcpy(dst->w, w, bytes);
    } else {
        const int blk = l->bits == 3 ? 128 : 32;
        int g = 1; while ((g * st) & (blk - 1)) g *= 2;
        const int nblk = g * st / blk;
        const int stride = nblk * (l->bits == 3 ? 48 : 16);
        int8_t *row = g_wk.row;
        for (int o = 0; o < l->out; o++) {
            if (!(o & (g - 1))) {
                if (l->bits == 3) planes(w, row, nblk);
                else nibbles(w, row, nblk);
                w += stride;
            }
            memcpy(dst->w + (size_t)o * (size_t)st, row + (size_t)(o & (g - 1)) * (size_t)st, (size_t)st);
        }
    }
    memset(dst->w + bytes, 0, 16);
#endif
}

static void kp_reg_passes(const kt_stack *S, int D) {
    for (int pi = 0; pi < S->n; pi++) {
        const kt_pass *p = S->p + pi;
        KP_CHECK((uint32_t)kp_npass < KP_COUNT(kp_passes));
        KP_CHECK(kp_f_used + 4u * (uint32_t)D <= KP_COUNT(kp_f_pool));
        kt_ps_pass *op = &kp_passes[kp_npass++];
        op->src = p;
        op->ts = kp_f_pool + kp_f_used; kp_f_used += (uint32_t)D;
        op->g  = kp_f_pool + kp_f_used; kp_f_used += (uint32_t)D;
        op->bi = kp_f_pool + kp_f_used; kp_f_used += (uint32_t)D;
        op->re = kp_f_pool + kp_f_used; kp_f_used += (uint32_t)D;
        const uint8_t *q = kt_ram + p->t;
        const int8_t *g = (const int8_t *)q + D, *bi = g + D, *re = bi + D;
        for (int i = 0; i < D; i++) {
            op->ts[i] = scale(p->t, i) * p->dss;
            op->g[i]  = (float)g[i] * p->gs;
            op->bi[i] = (float)bi[i] * p->bs;
            op->re[i] = (float)re[i] * p->rs;
        }
    }
}

static inline const kt_ps_lin *kp_find_lin(const kt_lin *l) {
    for (int i = 0; i < kp_nlin; i++)
        if (kp_lins[i].src == l) return &kp_lins[i];
    return NULL;
}

static inline const kt_ps_pass *kp_find_pass(const kt_pass *p) {
    for (int i = 0; i < kp_npass; i++)
        if (kp_passes[i].src == p) return &kp_passes[i];
    return NULL;
}

static COLD void kt_psram_init(void) {
    kp_nlin = 0; kp_npass = 0; kp_f_used = 0;
#ifdef KT_PSRAM_UNPACK
    kp_w_used = 0;
#endif
    /* Register hottest layers first for 1-2 iteration lookup. */
    kp_reg_lin(&kt_d_up[0]); kp_reg_lin(&kt_d_dn[0]);
    kp_reg_lin(&kt_BH); kp_reg_lin(&kt_BN); kp_reg_lin(&kt_BP);
    kp_reg_lin(&kt_out); kp_reg_lin(&kt_cin);
    kp_reg_lin(&kt_a_up[0]); kp_reg_lin(&kt_a_dn[0]);
    kp_reg_lin(&kt_fin); kp_reg_lin(&kt_pit);
    kp_reg_lin(&kt_enc_up[0]); kp_reg_lin(&kt_enc_up[1]);
    kp_reg_lin(&kt_enc_dn[0]); kp_reg_lin(&kt_enc_dn[1]);
    kp_reg_lin(&kt_dur);

    kp_reg_passes(&kt_d, KT_DD);
    kp_reg_passes(&kt_a, KT_DA);
    kp_reg_passes(&kt_enc, KT_DP);

    const uint8_t *ks = kt_ram + KT_BSCALE;
    for (int k = 0; k < KT_NC; k++) kp_bscale[k] = f_exp((float)(ks[k] ^ 128) * -0.0288811325f);
    const int8_t *mt = (const int8_t *)kt_ram + KT_MEANS;
    for (int b = 0; b < NB; b++) {
        kp_meanH[b] = (float)mt[b] * kt_mHs;
        kp_meanN[b] = (float)mt[NB + b] * kt_mNs;
        kp_pha[b]   = (float)mt[2 * NB + b] * kt_pas;
        kp_phb[b]   = (float)mt[3 * NB + b] * kt_pbs;
    }
}

#endif

#include "kanti.h"
#include "engine/kt.h"
#include "engine/g2p.h"
#include <string.h>

static unsigned busy;
typedef struct { kanti_sink write; void *user; kanti_result result; } output;
static void send_block(const int16_t *pcm, int n, void *user) {
    output *o = user;
    if (o->result.status != KANTI_OK) return;
    if (o->write(pcm, (size_t)n, o->user)) o->result.status = KANTI_SINK_ERROR;
    else o->result.count += (size_t)n;
}
static int space(char c) { return c == ' ' || (c >= 9 && c <= 13); }

kanti_result kanti_stream(const char *text, uint32_t seed, kanti_sink sink, void *user) {
    output o = {sink, user, {KANTI_OK, 0}};
    if (text) while (space(*text)) ++text;
    if (!text || !*text) return (kanti_result){KANTI_EMPTY, 0};
    if (!sink) return (kanti_result){KANTI_INVALID, 0};
    if (__atomic_exchange_n(&busy, 1, __ATOMIC_ACQUIRE)) return (kanti_result){KANTI_BUSY, 0};
#ifdef KANTI_EXTERNAL_WORKSPACE
    extern int kanti_prepare_workspace(void);
    if (!kanti_prepare_workspace()) {
        __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
        return (kanti_result){KANTI_NO_SPACE, 0};
    }
#endif
#if defined(KT_DUAL) && !defined(KANTI_SMALL)
    extern void kanti_dual_prepare(void);
    kanti_dual_prepare();
#endif
    kt_init();
    /* kt_say splits phonemes internally. Bound its 1024-ID input even for
       paragraphs of numbers, which can expand into many spoken words. */
    static char part[513];
    static uint8_t ids[1024];
    while (*text && o.result.status == KANTI_OK) {
        size_t n = 0;
        while (n < sizeof part - 1 && text[n]) ++n;
        for (;;) {
            if (text[n]) {
                size_t cut = n;
                while (cut && !space(text[cut])) --cut;
                if (cut) n = cut;
            }
            memcpy(part, text, n);
            part[n] = 0;
            if (esp_g2p_text_to_ids(part, ids, sizeof ids, NULL) < (int)sizeof ids) break;
            n /= 2;
        }
        if (kt_say(part, seed, send_block, &o) < 0) o.result.status = KANTI_NO_SPEECH;
        text += n;
        while (space(*text)) ++text;
    }
    __atomic_store_n(&busy, 0, __ATOMIC_RELEASE);
    return o.result;
}

typedef struct { int16_t *p; size_t left; } buffer;
static int collect(const int16_t *pcm, size_t n, void *user) {
    buffer *b = user;
    if (n > b->left) return 1;
    memcpy(b->p, pcm, n * sizeof *pcm);
    b->left -= n;
    b->p += n;
    return 0;
}
kanti_result kanti_say(const char *text, uint32_t seed, int16_t *pcm, size_t capacity) {
    if (!pcm) return (kanti_result){KANTI_INVALID, 0};
    buffer b = {pcm, capacity};
    kanti_result r = kanti_stream(text, seed, collect, &b);
    if (r.status == KANTI_SINK_ERROR) r.status = KANTI_NO_SPACE;
    return r;
}

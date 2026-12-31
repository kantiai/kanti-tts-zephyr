#pragma once
#include "board.h"
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
#define KANTI_SAMPLE_RATE 24000
#define KANTI_SEED 0x5EED1234u
typedef enum {
    KANTI_OK, KANTI_EMPTY, KANTI_BUSY, KANTI_NO_SPACE, KANTI_SINK_ERROR,
    KANTI_INVALID, KANTI_NO_SPEECH
} kanti_status;
typedef int (*kanti_sink)(const int16_t *, size_t, void *); /* return zero on success */
typedef struct {
    kanti_status status;
    size_t count;
} kanti_result;
kanti_result kanti_stream(const char *text, uint32_t seed, kanti_sink sink, void *user);
kanti_result kanti_say(const char *text, uint32_t seed, int16_t *pcm, size_t capacity);
#ifdef __cplusplus
}
#endif

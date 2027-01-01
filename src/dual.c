/* ESP-IDF on a chip with two cores: the sound half runs on the second core. */
#include "board.h"
#if defined(KT_DUAL) && !defined(KANTI_SMALL)
#include "engine/kt_dual_freertos.c.inc"
void kanti_dual_prepare(void) {
    static int ready;
    if (!ready) { kt_dual_start(); ready = 1; }
}
#endif

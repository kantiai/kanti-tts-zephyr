#include "board.h"
#ifdef __clang__
#pragma clang fp contract(off)
#elif defined(__GNUC__)
#pragma GCC optimize ("no-fast-math","fp-contract=off","wrapv","no-strict-aliasing")
#endif
#ifndef KT_WEIGHTS
#define KT_WEIGHTS "kt_weights.h"
#endif
#if defined(ESP_PLATFORM) || defined(ARDUINO_ARCH_ESP32)
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#define KT_TICK
static void pause_if_due(void) {
    static TickType_t last;
    TickType_t now = xTaskGetTickCount();
    if ((TickType_t)(now - last) >= pdMS_TO_TICKS(100)) {
        last = now;
        vTaskDelay(1);
    }
}
#ifdef KANTI_SMALL
void kt_tick(int done, int total) { (void)done; (void)total; pause_if_due(); }
#else
void kt_tick(void) { pause_if_due(); }
#endif
#endif
#ifdef KANTI_SMALL
#define KT_MAX_TOK 128
#ifdef KANTI_EXTERNAL_WORKSPACE
/* The Arduino WROVER linker maps ordinary .bss to internal RAM. Bind two
 * arrays as pointers to arrays. Their dimensions and sizeof stay in the
 * original source and the wrapper owns the backing memory. */
#define g_hist (*kanti_history)
#define g_enc (*kanti_encoder)
#endif
#include "engine/kt_c3.c.inc"
#ifdef KANTI_EXTERNAL_WORKSPACE
#undef g_hist
#undef g_enc
#ifndef KANTI_TEST_PSRAM
#include "esp_heap_caps.h"
#endif
int kanti_prepare_workspace(void) {
    if (kanti_history) return 1;
    const size_t offset = (sizeof *kanti_history + 15u) & ~(size_t)15;
#ifdef KANTI_TEST_PSRAM
    static unsigned char storage[59904 + 16384] __attribute__((aligned(16)));
    if (offset + sizeof *kanti_encoder > sizeof storage) return 0;
    unsigned char *block = storage;
#else
    unsigned char *block = heap_caps_aligned_alloc(16, offset + sizeof *kanti_encoder,
                                                   MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!block) return 0;
#endif
    kanti_history = (void *)block;
    kanti_encoder = (void *)(block + offset);
    return 1;
}
#endif
#else
#if defined(__IMXRT1062__)
/* Teensy copies ordinary rodata to DTCM. Keep the table in XIP flash. */
#include <stdint.h>
static const uint8_t kt_ram[237936] __attribute__((section(".progmem.kanti")));
#endif
/* Faster kernels with the same samples. Each one switches itself off on a
 * chip that does not have the instructions. */
#ifndef KT_CHIP_FAST
#define KT_CHIP_FAST
#endif
#ifndef KT_ARM_DSP
#define KT_ARM_DSP
#endif
#ifndef KT_RV32_FAST
#define KT_RV32_FAST
#endif
#define KT_TABLES "kt_tables.h"
#include "engine/kt.c.inc"
#endif

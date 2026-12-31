#pragma once
#if defined(ESP_PLATFORM) || defined(ARDUINO_ARCH_ESP32)
#include "sdkconfig.h"
#endif
#if defined(ESP8266) || defined(ARDUINO_ARCH_ESP8266) || defined(CONFIG_IDF_TARGET_ESP32C6) || \
    defined(ARDUINO_ESP32C6_DEV) || defined(CONFIG_SOC_SERIES_ESP32C6) || \
    (defined(PICO_RP2040) && PICO_RP2040) || defined(ARDUINO_RASPBERRY_PI_PICO) || \
    defined(ARDUINO_RASPBERRY_PI_PICO_W) || defined(CONFIG_SOC_RP2040) || \
    defined(STM32F407xx) || defined(STM32F407VG) || defined(CONFIG_SOC_STM32F407XX) || \
    defined(NRF52840_XXAA) || defined(NRF52840) || defined(CONFIG_SOC_NRF52840) || \
    defined(ARDUINO_ARCH_NRF52840) || defined(ARDUINO_ARCH_NRF52) || defined(ARDUINO_ARCH_RENESAS_UNO) || \
    defined(ARDUINO_ARCH_AVR) || defined(__ARM_ARCH_6M__)
#error "Kanti Tiny needs more RAM. Choose ESP32-C3 or ESP32-S3."
#endif
#if defined(CONFIG_IDF_TARGET_ESP32) || defined(CONFIG_SOC_SERIES_ESP32) || defined(ARDUINO_ESP32_DEV)
#if (defined(ARDUINO) && !defined(BOARD_HAS_PSRAM)) || (!defined(ARDUINO) && !defined(CONFIG_SPIRAM))
#error "Classic ESP32 needs PSRAM. Enable it on WROVER or choose ESP32-S3."
#endif
#endif
#if defined(CONFIG_IDF_TARGET_ESP32) || defined(KANTI_TEST_PSRAM)
#define KANTI_EXTERNAL_WORKSPACE 1
#endif
#if defined(CONFIG_IDF_TARGET_ESP32C3) || defined(KANTI_EXTERNAL_WORKSPACE) || defined(ARDUINO_NANO_ESP32) || defined(KANTI_COMPACT)
#define KANTI_SMALL 1
#endif

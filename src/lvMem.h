#pragma once

// LVGL's memory functions (LV_MEM_CUSTOM_* in lv_conf.h).
//
// WT32-SC01: its ESP32 has little internal RAM, and malloc() puts every block
// under 4 KB there (CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL), which is every LVGL
// object, style and label text. Those go to the PSRAM instead, leaving the
// internal RAM to what needs it (task stacks, WiFi, TLS, the OTA update).
// Without PSRAM, or when it is full, they fall back to the internal RAM.
// Other boards: plain malloc().

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void * lvMemAlloc(size_t size);
void * lvMemRealloc(void * ptr, size_t size);
void lvMemFree(void * ptr);

#ifdef __cplusplus
}
#endif

// MokaBot: DOOM's large arrays live in PSRAM. The ESP32-S3's internal RAM
// cannot hold them (they overflowed it by about 200 KB) and this framework
// cannot place static data in PSRAM, so they are pointers, allocated by
// doom_psram_init() before the engine starts (doomgeneric_Create()).
#ifndef DOOM_PSRAM_H
#define DOOM_PSRAM_H

#include <stddef.h>

// calloc in PSRAM; stops with an error message when it fails.
void *doom_psram_calloc(size_t count, size_t size);
// Allocates every moved array (call once, before doomgeneric_Create()).
void doom_psram_init(void);

#endif

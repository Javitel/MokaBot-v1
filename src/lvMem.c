#include "lvMem.h"
#include <stdlib.h>
#include <esp_heap_caps.h>

#if defined(BOARD_WT32_SC01)

#define LV_PSRAM_CAPS    (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#define LV_INTERNAL_CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)

void * lvMemAlloc(size_t size)
{
    void * block = heap_caps_malloc(size, LV_PSRAM_CAPS);
    return block ? block : heap_caps_malloc(size, LV_INTERNAL_CAPS);
}

void * lvMemRealloc(void * ptr, size_t size)
{
    // Moves a block still in the internal RAM (a fallback) to the PSRAM when
    // it grows; on failure the old block is left as it was.
    void * block = heap_caps_realloc(ptr, size, LV_PSRAM_CAPS);
    if(block == NULL && size > 0) block = heap_caps_realloc(ptr, size, LV_INTERNAL_CAPS);
    return block;
}

void lvMemFree(void * ptr)
{
    heap_caps_free(ptr);
}

#else

void * lvMemAlloc(size_t size) { return malloc(size); }
void * lvMemRealloc(void * ptr, size_t size) { return realloc(ptr, size); }
void lvMemFree(void * ptr) { free(ptr); }

#endif

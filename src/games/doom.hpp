#pragma once

// DOOM easter egg (doomgeneric, GPL-2.0): swipe up on the main screen.
// Only in the unreleased games build (MOKA_DOOM); a no-op elsewhere.

#ifdef __cplusplus
extern "C" {
#endif

#if defined(MOKA_DOOM)
void doomOpen(void);
#else
static inline void doomOpen(void) {}
#endif

#ifdef __cplusplus
}
#endif

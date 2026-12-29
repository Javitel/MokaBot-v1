#pragma once

// Game Boy: swipe down on the main screen to open it. Built in with
// MOKA_GAMEBOY, set in platformio.ini for the boards with an SD card slot and
// PSRAM (JC3248W535, Waveshare 3.5B / 3.5); a no-op elsewhere.
// C-compatible so the LVGL UI code can call it.

#ifdef __cplusplus
extern "C" {
#endif

#if defined(MOKA_GAMEBOY)
// Switches the moka OFF and starts the game list (on its own task). The
// board restarts into MokaBot when the player swipes up to leave.
void gameboyOpen(void);
#else
static inline void gameboyOpen(void) {}
#endif

#ifdef __cplusplus
}
#endif

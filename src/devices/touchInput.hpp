#pragma once

// Touch input, shared by every board (touchInput.cpp). A task polls the
// board's touch controller every pollMs on CORE_I2C (with the other I2C
// users) and queues each press / release, which LVGL then reads in order, so
// a quick tap made between two LVGL reads is never lost.

#include <stdint.h>

// Board hook: reads the touch controller now. Up to max points, in screen
// coordinates (480x320 landscape). Returns the number of fingers (0: none),
// or -1 when the controller had no new data (keep the previous state).
int boardTouchRead(int16_t *xs, int16_t *ys, int max);

// Registers the LVGL touch driver and starts the polling task. Call after
// the LVGL display is registered.
void touchInputBegin(uint32_t pollMs);
// Stops the polling task (a game reads the controller itself).
void touchInputStop();
// For the games: reads the controller now (boardTouchRead).
int displayReadTouchPoints(int16_t *xs, int16_t *ys, int max);
// For the games: displayReadTouchPoints() with the lifts debounced. Fewer
// fingers than before (a release, or one of two fingers lifting) is only
// reported once it has lasted GAME_TOUCH_RELEASE_MS; until then the previous
// points are returned. A finger held on a button is sometimes reported as
// lifted for a single read, which the games took as a second click. New
// fingers and movements pass straight through. Up to 2 points.
int gameReadTouchPoints(int16_t *xs, int16_t *ys, int max);

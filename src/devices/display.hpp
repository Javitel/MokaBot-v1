#pragma once

// The board's display, the same interface on every board: the UI is 480x320
// landscape. Each board's driver (wt32-sc01.cpp, waveshare-s3-touch-lcd-3.5b.cpp,
// waveshare-s3-touch-lcd-3.5.cpp, jc3248w535.cpp, selected by its BOARD_*
// build flag) implements it, using the shared parts in this folder:
// touchInput (touch -> LVGL), canvasDisplay (Arduino_GFX canvas boards: LVGL
// drawing and the games' screen access), axs15231bTouch and ft6336Touch (the
// touch controllers), beep / i2sBeep and es8311Codec.

#define screenWidth  480
#define screenHeight 320

// Starts the panel, backlight, touch and their buses (and Wire on the sensor
// pins), initialises LVGL and registers its display and touch drivers. Call
// once from setup() before ui_init().
void displayInit();

#include <stdint.h>

#define BACKLIGHT_MIN_PERCENT 5   // never fully dark: the screen must stay usable

#ifdef __cplusplus
extern "C" {
#endif
// Backlight brightness, BACKLIGHT_MIN_PERCENT-100 % (clamped). Each board
// starts at its own default (displayDefaultBacklight()) in displayInit();
// the saved setting is applied right after (ui_load_device_settings()).
void displaySetBacklight(uint8_t percent);
uint8_t displayDefaultBacklight(void);
#ifdef __cplusplus
}
#endif

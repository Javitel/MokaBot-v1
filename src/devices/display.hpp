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

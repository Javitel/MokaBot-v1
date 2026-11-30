#pragma once

// Boards drawn through an Arduino_GFX full-frame canvas (Waveshare
// ESP32-S3-Touch-LCD-3.5B and Guition JC3248W535, both AXS15231B over QSPI):
// the LVGL display driver, and direct screen access for the games
// (canvasDisplay.cpp). The AXS15231B does not handle partial window writes
// reliably over QSPI, so LVGL draws into the canvas, which is pushed to the
// panel in one go once LVGL has finished a refresh.

#include <stdint.h>
#include "display.hpp"

class Arduino_Canvas;
class Arduino_GFX;

// The board's canvas (already begun): registers the LVGL display. nativeW x
// nativeH is the panel's portrait size, rotation the canvas rotation (1 or 3)
// that turns it to 480x320.
void canvasDisplayBegin(Arduino_Canvas *canvas, uint16_t nativeW, uint16_t nativeH, uint8_t rotation);

// ---- Games (src/games/) ----

// Stops the LVGL touch task (the game reads the controller itself, see
// displayReadTouchPoints() in touchInput.hpp) and returns the canvas (480x320
// landscape) to draw on directly; flush() pushes it to the panel.
Arduino_GFX *displayGameBegin();

// Draws the screen band from row gy, srcH * 2 rows high and the full screen
// width, into the canvas: a srcW x srcH picture of 2-bit shades scaled x2
// with its left edge at column gameX, black around it, and an overlay on top.
// overlay holds one id (0-15) per pixel of the band, column by column
// (screenWidth columns of srcH * 2); the pixel's colour is colors[id][base],
// base being the game shade (0-3) or 4 outside the game. columnHasOverlay[x]
// (screenWidth flags) is false for columns with id 0 only: their mask is not
// read. Columns outside the game are only drawn when redrawAll is set (the
// first frame, and when the colours changed).
void displayGameBlit(const uint8_t *shades, int16_t srcW, int16_t srcH, int16_t gameX, int16_t gy,
                     const uint8_t *overlay, const uint8_t *columnHasOverlay,
                     const uint16_t (*colors)[5], bool redrawAll);

// Draws an 8-bit srcW x srcH picture (stored column by column, srcH bytes per
// column, so each screen column reads straight through memory; palette: 256
// RGB565 colours) stretched to the full screen width and dstH rows from row
// dstY, into the canvas. overlay (screenWidth columns of dstH ids, column by
// column; columns without any id flagged 0 in columnHasOverlay) puts controls
// on top: id k is drawn with idColours[k] mixed by idModes[k] (1: half
// picture, half colour; 2: darkened picture; other: solid colour).
void displayBlitIndexed(const uint8_t *src, int16_t srcW, int16_t srcH, const uint16_t *palette,
                        int16_t dstY, int16_t dstH, const uint8_t *overlay, const uint8_t *columnHasOverlay,
                        const uint16_t *idColours, const uint8_t *idModes);

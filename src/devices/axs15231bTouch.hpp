#pragma once

// Touch controller integrated in the AXS15231B display driver (Waveshare
// ESP32-S3-Touch-LCD-3.5B and Guition JC3248W535), shared protocol.

#include <stdint.h>

class TwoWire;

// Reads up to max points (2 at most) from the controller at 0x3B on wire,
// mapped from the panel's native portrait coordinates (nativeW x nativeH) to
// the landscape screen for the canvas rotation (1 or 3). Same return as
// boardTouchRead(): fingers, 0 when released, -1 for a frame without data
// (the controller also sends those while a finger is held).
int axs15231bTouchRead(TwoWire &wire, uint16_t nativeW, uint16_t nativeH, uint8_t rotation,
                       int16_t *xs, int16_t *ys, int max);

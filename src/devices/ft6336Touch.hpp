#pragma once

// FT6336 (FT5x06 family) capacitive touch controller, as on the WT32-SC01 and
// the Waveshare ESP32-S3-Touch-LCD-3.5 (ft6336Touch.cpp). It reports the
// fingers down at the moment it is read (nothing latched), so it must be
// polled faster than the lift between two quick taps.

#include <stdint.h>

class TwoWire;

// Reads up to max (1 or 2) points over wire, mapped from the panel's native
// portrait nativeW x nativeH to the landscape screen of the given rotation
// (1 or 3, as the display's). Returns the number of fingers (0: none), or -1
// when the read failed or returned nothing valid (keep the previous state).
int ft6336TouchRead(TwoWire &wire, uint16_t nativeW, uint16_t nativeH, uint8_t rotation,
                    int16_t *xs, int16_t *ys, int max);

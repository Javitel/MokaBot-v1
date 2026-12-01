#if defined(BOARD_WT32_SC01) || defined(BOARD_WAVESHARE_S3_TOUCH_LCD_35)

#include "ft6336Touch.hpp"
#include <Arduino.h>
#include <Wire.h>

#define FT6336_ADDR      0x38
#define FT6336_REG_DATA  0x02   // TD_STATUS, then 6 bytes per point (XH XL YH YL ...)

int ft6336TouchRead(TwoWire &wire, uint16_t nativeW, uint16_t nativeH, uint8_t rotation,
                    int16_t *xs, int16_t *ys, int max) {
  if (max < 1) return -1;
  if (max > 2) max = 2;
  // Only the points asked for: one point is 5 bytes, two are 11.
  uint8_t data[1 + 6 * 2];
  uint8_t length = max == 1 ? 5 : 11;
  wire.beginTransmission(FT6336_ADDR);
  wire.write(FT6336_REG_DATA);
  if (wire.endTransmission() != 0) return -1;
  if (wire.requestFrom((uint8_t)FT6336_ADDR, length) != length) return -1;
  wire.readBytes(data, length);
  uint8_t points = data[0] & 0x0F;
  if (points == 0) return 0;
  if (points > 2) return -1;

  int count = 0;
  for (int k = 0; k < points && k < max; k++) {
    const uint8_t *point = data + 1 + 6 * k;
    uint16_t x = ((point[0] & 0x0F) << 8) | point[1];
    uint16_t y = ((point[2] & 0x0F) << 8) | point[3];
    if (x >= nativeW || y >= nativeH) continue;
    // Native portrait -> rotated landscape (as the panel's rotation).
    if (rotation == 1) {
      xs[count] = y;
      ys[count] = (nativeW - 1) - x;
    }
    else {
      xs[count] = (nativeH - 1) - y;
      ys[count] = x;
    }
    count++;
  }
  return count ? count : -1;
}

#endif

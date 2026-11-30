#if defined(BOARD_WAVESHARE_S3_TOUCH_LCD_35B) || defined(BOARD_JC3248W535)

#include "axs15231bTouch.hpp"
#include <Arduino.h>
#include <Wire.h>

#define AXS_TOUCH_ADDR 0x3B

int axs15231bTouchRead(TwoWire &wire, uint16_t nativeW, uint16_t nativeH, uint8_t rotation,
                       int16_t *xs, int16_t *ys, int max) {
  static const uint8_t cmd[11] = {0xb5, 0xab, 0xa5, 0x5a, 0x00, 0x00, 0x00, 0x0e, 0x00, 0x00, 0x00};
  uint8_t data[14] = {0};
  wire.beginTransmission(AXS_TOUCH_ADDR);
  wire.write(cmd, sizeof(cmd));
  if (wire.endTransmission() != 0) return -1;
  if (wire.requestFrom((uint8_t)AXS_TOUCH_ADDR, (uint8_t)sizeof(data)) != sizeof(data)) return -1;
  wire.readBytes(data, sizeof(data));

  // Like Waveshare's driver: frames without valid data (also sent while a
  // finger is held) keep the previous state; only an explicit "no touch"
  // frame releases. Releasing on every empty frame broke a long press into
  // several short ones, so LV_EVENT_LONG_PRESSED never fired.
  if (data[1] == 0 || data[2] == 0 || data[3] < 2 || data[5] < 2) return -1;
  if (data[0] == 0xff || data[1] > 2) return 0;

  int count = 0;
  for (int k = 0; k < data[1] && count < max; k++) {
    const uint8_t *point = data + 2 + 6 * k;
    uint16_t x = ((point[0] & 0x0F) << 8) | point[1];
    uint16_t y = ((point[2] & 0x0F) << 8) | point[3];
    if (x >= nativeW || y >= nativeH) continue;
    // Native portrait -> rotated landscape.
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
  // Points outside the panel: treat as a frame without data.
  return count ? count : -1;
}

#endif

#if defined(BOARD_JC3248W535)

// Guition JC3248W535: what is specific to this board. The LVGL glue, touch
// handling and beeps are shared (canvasDisplay, touchInput, axs15231bTouch,
// beep / i2sBeep in this folder).

#include <Arduino.h>
#include <Wire.h>
#include <Arduino_GFX_Library.h>
#include "display.hpp"
#include "canvasDisplay.hpp"
#include "touchInput.hpp"
#include "axs15231bTouch.hpp"
#include "beep.hpp"
#include "i2sBeep.hpp"
#include "boardPins.hpp"
#include "i2cRecover.hpp"

// Display pins from Arduino_GFX's own definition of this board (JC3248W535
// in its Arduino_GFX_dev_device.h); touch bus from the board's published
// pinout.

// LCD: AXS15231B, 320x480 portrait native, QSPI. No reset line.
#define LCD_QSPI_CS   45
#define LCD_QSPI_CLK  47
#define LCD_QSPI_D0   21
#define LCD_QSPI_D1   48
#define LCD_QSPI_D2   40
#define LCD_QSPI_D3   39
#define LCD_BL        1    // HIGH = on
#define LCD_WIDTH     320
#define LCD_HEIGHT    480
// Landscape to match the 480x320 UI: 1 or 3 (use the other if upside down).
#define DISPLAY_ROTATION 1

// Touch controller integrated in the AXS15231B, on the board's internal I2C
// bus. That bus is not on any connector, so the moka's sensors use a second
// bus on the P3 / P4 connector (PIN_SENSOR_SDA / SCL in boardPins.hpp, Wire);
// the touch gets Wire1, alone on it, at 400 kHz.
#define TOUCH_SDA     4
#define TOUCH_SCL     8
#define TouchWire     Wire1

// Audio: I2S amplifier driving the speaker connector. It takes I2S directly
// (no codec to set up, no MCLK), unlike the Waveshare's ES8311.
#define I2S_BCK_PIN   42
#define I2S_LRCK_PIN  2
#define I2S_DOUT_PIN  41
// No codec volume: the level is the amplitude. 100 % volume; the 70 %
// default gives about the earlier fixed 6000.
#define BEEP_AMPLITUDE 12000

static Arduino_DataBus *bus = new Arduino_ESP32QSPI(
    LCD_QSPI_CS, LCD_QSPI_CLK, LCD_QSPI_D0, LCD_QSPI_D1, LCD_QSPI_D2, LCD_QSPI_D3);
// Init sequence "type1", the one Arduino_GFX uses for this board.
static Arduino_GFX *panel = new Arduino_AXS15231B(
    bus, GFX_NOT_DEFINED /* RST */, 0, false, LCD_WIDTH, LCD_HEIGHT, 0, 0, 0, 0,
    axs15231b_320480_type1_init_operations, sizeof(axs15231b_320480_type1_init_operations));
static Arduino_Canvas *gfx = new Arduino_Canvas(LCD_WIDTH, LCD_HEIGHT, panel, 0, 0, DISPLAY_ROTATION);

// Backlight: PWM on LCD_BL (0-255). Default 78 % (the earlier fixed 200).
#define BACKLIGHT_DEFAULT_PERCENT 78

void displaySetBacklight(uint8_t percent) {
  if (percent < BACKLIGHT_MIN_PERCENT) percent = BACKLIGHT_MIN_PERCENT;
  if (percent > 100) percent = 100;
  analogWrite(LCD_BL, (percent * 255 + 50) / 100);
}

uint8_t displayDefaultBacklight(void) { return BACKLIGHT_DEFAULT_PERCENT; }

int boardTouchRead(int16_t *xs, int16_t *ys, int max) {
  return axs15231bTouchRead(TouchWire, LCD_WIDTH, LCD_HEIGHT, DISPLAY_ROTATION, xs, ys, max);
}

void displayInit() {
  // Sensors (ADS1115, BMP280) on the P3 / P4 connector.
  i2cBusRecover(PIN_SENSOR_SDA, PIN_SENSOR_SCL);
  Wire.begin(PIN_SENSOR_SDA, PIN_SENSOR_SCL);
  // Touch on the internal bus.
  i2cBusRecover(TOUCH_SDA, TOUCH_SCL);
  TouchWire.begin(TOUCH_SDA, TOUCH_SCL, 400000);
  TouchWire.setTimeOut(I2C_TIMEOUT_MS);

  if (!gfx->begin()) Serial.println("Display init failed");
  gfx->fillScreen(RGB565_BLACK);
  gfx->flush();
  pinMode(LCD_BL, OUTPUT);
  displaySetBacklight(BACKLIGHT_DEFAULT_PERCENT);

  canvasDisplayBegin(gfx, LCD_WIDTH, LCD_HEIGHT, DISPLAY_ROTATION);
  touchInputBegin(BOARD_TOUCH_POLL_MS);
}

bool boardBeepBegin() { return i2sBeepBegin(I2S_BCK_PIN, I2S_LRCK_PIN, I2S_DOUT_PIN, -1, -1, BEEP_AMPLITUDE); }
void boardBeepConfigure(uint16_t freqHz, uint8_t volumePercent) { i2sBeepConfigure(freqHz, volumePercent); }
void boardBeepTone() { i2sBeepTone(); }
void boardBeepSilence(uint32_t ms) { i2sBeepSilence(ms); }

#endif // BOARD_JC3248W535

#if defined(BOARD_WAVESHARE_S3_TOUCH_LCD_35B)

// Waveshare ESP32-S3-Touch-LCD-3.5B: what is specific to this board. The LVGL
// glue, touch handling and beeps are shared (canvasDisplay, touchInput,
// axs15231bTouch, beep / i2sBeep in this folder).

#include <Arduino.h>
#include <Wire.h>
#include <Arduino_GFX_Library.h>
#include "display.hpp"
#include "canvasDisplay.hpp"
#include "touchInput.hpp"
#include "axs15231bTouch.hpp"
#include "beep.hpp"
#include "i2sBeep.hpp"
#include "es8311Codec.hpp"
#include "boardPins.hpp"
#include "i2cRecover.hpp"

// Pins and addresses from Waveshare's ESP32-S3-Touch-LCD-3.5B examples.

// LCD: AXS15231B, 320x480 portrait native, QSPI
#define LCD_QSPI_CS   12
#define LCD_QSPI_CLK  5
#define LCD_QSPI_D0   1
#define LCD_QSPI_D1   2
#define LCD_QSPI_D2   3
#define LCD_QSPI_D3   4
#define LCD_BL        6
#define LCD_WIDTH     320
#define LCD_HEIGHT    480
// Landscape to match the 480x320 UI: 1 or 3 (use the other if upside down).
#define DISPLAY_ROTATION 3

// One I2C bus (PIN_SENSOR_SDA / SCL, Wire) for everything: touch, TCA9554 IO
// expander, AXP2101, RTC, IMU, codec and the moka's sensors.

// TCA9554 IO expander; EXIO1 drives the reset of the LCD and touch controller
#define TCA9554_ADDR        0x20
#define TCA9554_REG_OUTPUT  0x01
#define TCA9554_REG_CONFIG  0x03
#define EXIO_LCD_RST        1

// Audio: ES8311 codec (configured over I2C) fed through I2S, drives the speaker
#define I2S_MCK_PIN   44
#define I2S_BCK_PIN   13
#define I2S_LRCK_PIN  15
#define I2S_DOUT_PIN  16
#define I2S_DIN_PIN   14
#define BEEP_VOLUME         60      // codec volume, 0-100
#define BEEP_AMPLITUDE      16000   // 100 % volume; the 70 % default is about the earlier 8000

static Arduino_DataBus *bus = new Arduino_ESP32QSPI(
    LCD_QSPI_CS, LCD_QSPI_CLK, LCD_QSPI_D0, LCD_QSPI_D1, LCD_QSPI_D2, LCD_QSPI_D3);
static Arduino_GFX *panel = new Arduino_AXS15231B(bus, -1 /* RST via expander */, 0, false, LCD_WIDTH, LCD_HEIGHT);
static Arduino_Canvas *gfx = new Arduino_Canvas(LCD_WIDTH, LCD_HEIGHT, panel, 0, 0, DISPLAY_ROTATION);

// Writes a TCA9554 register, retrying a failed transfer. False if it never
// went through (the panel then stays in reset: black screen, no touch).
static bool tca9554Write(uint8_t reg, uint8_t value) {
  uint8_t error = 0;
  for (int attempt = 0; attempt < 3; attempt++) {
    Wire.beginTransmission(TCA9554_ADDR);
    Wire.write(reg);
    Wire.write(value);
    error = Wire.endTransmission();
    if (error == 0) return true;
    delay(2);
  }
  Serial.printf("TCA9554: write of register %u failed (I2C error %u)\n", reg, error);
  return false;
}

// Pulses EXIO1 of the TCA9554 to reset the LCD and touch controller.
// Only EXIO1 is made an output; the other expander pins stay inputs.
static void resetPanel() {
  const uint8_t rstMask = 1 << EXIO_LCD_RST;
  bool ok = tca9554Write(TCA9554_REG_OUTPUT, 0xFF);
  ok &= tca9554Write(TCA9554_REG_CONFIG, (uint8_t)~rstMask);
  delay(10);
  ok &= tca9554Write(TCA9554_REG_OUTPUT, (uint8_t)~rstMask);
  delay(10);
  ok &= tca9554Write(TCA9554_REG_OUTPUT, 0xFF);
  delay(200);
  Serial.printf("Display: panel reset through the TCA9554 %s\n", ok ? "done" : "FAILED");
}

// Backlight: PWM on LCD_BL (0-255). Default 39 % (the earlier fixed 100).
#define BACKLIGHT_DEFAULT_PERCENT 39

void displaySetBacklight(uint8_t percent) {
  if (percent < BACKLIGHT_MIN_PERCENT) percent = BACKLIGHT_MIN_PERCENT;
  if (percent > 100) percent = 100;
  analogWrite(LCD_BL, (percent * 255 + 50) / 100);
}

uint8_t displayDefaultBacklight(void) { return BACKLIGHT_DEFAULT_PERCENT; }

int boardTouchRead(int16_t *xs, int16_t *ys, int max) {
  return axs15231bTouchRead(Wire, LCD_WIDTH, LCD_HEIGHT, DISPLAY_ROTATION, xs, ys, max);
}

void displayInit() {
  i2cBusRecover(PIN_SENSOR_SDA, PIN_SENSOR_SCL);
  // 400 kHz: every chip on this bus supports it (IO expander, PMU, RTC, IMU,
  // codec, touch, and the moka's ADS1115 and BMP280). If the sensors on their
  // cable read errors, lower it (long wires may not cope).
  Wire.begin(PIN_SENSOR_SDA, PIN_SENSOR_SCL, 400000);
  resetPanel();

  if (!gfx->begin()) Serial.println("Display init failed");
  gfx->fillScreen(RGB565_BLACK);
  gfx->flush();
  pinMode(LCD_BL, OUTPUT);
  displaySetBacklight(BACKLIGHT_DEFAULT_PERCENT);

  canvasDisplayBegin(gfx, LCD_WIDTH, LCD_HEIGHT, DISPLAY_ROTATION);
  touchInputBegin(BOARD_TOUCH_POLL_MS);
}

bool boardBeepBegin() {
  if (!es8311CodecBegin(I2S_BEEP_SAMPLE_RATE, BEEP_VOLUME)) return false;
  return i2sBeepBegin(I2S_BCK_PIN, I2S_LRCK_PIN, I2S_DOUT_PIN, I2S_DIN_PIN, I2S_MCK_PIN, BEEP_AMPLITUDE);
}
void boardBeepConfigure(uint16_t freqHz, uint8_t volumePercent) { i2sBeepConfigure(freqHz, volumePercent); }
void boardBeepTone() { i2sBeepTone(); }
void boardBeepSilence(uint32_t ms) { i2sBeepSilence(ms); }

#endif // BOARD_WAVESHARE_S3_TOUCH_LCD_35B

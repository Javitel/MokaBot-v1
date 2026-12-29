#if defined(BOARD_WAVESHARE_S3_TOUCH_LCD_35)

// Waveshare ESP32-S3-Touch-LCD-3.5 (not the 3.5B): what is specific to this
// board. ST7796 panel over SPI and an FT6336 touch controller, where the 3.5B
// has an AXS15231B over QSPI with built-in touch; the I2C bus, the TCA9554
// reset, the ES8311 codec and the PSRAM are the same. Touch handling and
// beeps are shared (touchInput, ft6336Touch, beep / i2sBeep, es8311Codec).

#include <Arduino.h>
#include <Wire.h>
#include <Arduino_GFX_Library.h>
#include <lvgl.h>
#include "display.hpp"
#include "touchInput.hpp"
#include "ft6336Touch.hpp"
#include "beep.hpp"
#include "i2sBeep.hpp"
#include "es8311Codec.hpp"
#include "boardPins.hpp"
#include "i2cRecover.hpp"
#if defined(MOKA_GAMEBOY)
#include "canvasDisplay.hpp"
#endif

// Pins from Waveshare's Arduino demos for this board (ESP32-S3-Touch-LCD-3.5
// demo, examples 01_audio_out, 04_es8311_example, 11_lvgl_arduino_v8).

// LCD: ST7796, 320x480 portrait native, SPI. No CS line (the panel is the
// only device on the bus); reset through the TCA9554 (EXIO1).
#define LCD_SPI_MOSI  1
#define LCD_SPI_MISO  2
#define LCD_SPI_SCLK  5
#define LCD_DC        3
#define LCD_BL        6
#define LCD_WIDTH     320
#define LCD_HEIGHT    480
// Landscape to match the 480x320 UI: 1 or 3 (use the other if upside down).
// Touch follows it.
#define DISPLAY_ROTATION 3

// One I2C bus (PIN_SENSOR_SDA / SCL, Wire, GPIO 8 / 7) for everything: touch
// (FT6336, 0x38), TCA9554, AXP2101, RTC, IMU, codec and the moka's sensors.

// TCA9554 IO expander; EXIO1 drives the reset of the LCD.
#define TCA9554_ADDR        0x20
#define TCA9554_REG_OUTPUT  0x01
#define TCA9554_REG_CONFIG  0x03
#define EXIO_LCD_RST        1
// EXIO7 enables the speaker amplifier (PA_CTRL in the schematic): driven
// high, or the beeps stay silent.
#define EXIO_PA_CTRL        7

// Audio: ES8311 codec fed through I2S. MCLK is on GPIO 12 here (the 3.5B
// uses 44: its GPIO 12 is the LCD's chip select).
#define I2S_MCK_PIN   12
#define I2S_BCK_PIN   13
#define I2S_LRCK_PIN  15
#define I2S_DOUT_PIN  16
#define I2S_DIN_PIN   14
#define BEEP_VOLUME    60     // codec volume, 0-100
#define BEEP_AMPLITUDE 16000   // 100 % volume; the 70 % default is about the earlier 8000

static Arduino_DataBus *bus = new Arduino_ESP32SPI(
    LCD_DC, GFX_NOT_DEFINED /* CS */, LCD_SPI_SCLK, LCD_SPI_MOSI, LCD_SPI_MISO);
// IPS panel (colours inverted), as in Waveshare's demo.
static Arduino_ST7796 *gfx = new Arduino_ST7796(
    bus, GFX_NOT_DEFINED /* RST via expander */, DISPLAY_ROTATION, true /* IPS */, LCD_WIDTH, LCD_HEIGHT);

// Writes a TCA9554 register, retrying a failed transfer.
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

// Pulses EXIO1 of the TCA9554 to reset the LCD, and switches the speaker
// amplifier on (EXIO7 high). Only EXIO1 and EXIO7 are made outputs; the other
// expander pins stay inputs.
static void resetPanel() {
  const uint8_t rstMask = 1 << EXIO_LCD_RST;
  const uint8_t outputs = rstMask | (1 << EXIO_PA_CTRL);
  bool ok = tca9554Write(TCA9554_REG_OUTPUT, 0xFF);
  ok &= tca9554Write(TCA9554_REG_CONFIG, (uint8_t)~outputs);
  delay(10);
  ok &= tca9554Write(TCA9554_REG_OUTPUT, (uint8_t)~rstMask);
  delay(10);
  ok &= tca9554Write(TCA9554_REG_OUTPUT, 0xFF);
  delay(200);
  if (!ok) Serial.println("Display: panel reset through the TCA9554 FAILED");
}

// lv debugging can be set in lv_conf.h
#if LV_USE_LOG != 0
static void lvglPrint(const char *buf) {
  Serial.printf(buf);
  Serial.flush();
}
#endif

// LVGL draws straight to the panel, a band at a time: over SPI partial
// window writes work (unlike the 3.5B's QSPI panel), so no full-frame canvas.
static lv_disp_draw_buf_t drawBuf;
static lv_color_t buf[screenWidth * 20];

static void lvglFlush(lv_disp_drv_t *disp, const lv_area_t *area, lv_color_t *color_p) {
  uint32_t w = (area->x2 - area->x1 + 1);
  uint32_t h = (area->y2 - area->y1 + 1);
#if (LV_COLOR_16_SWAP != 0)
  gfx->draw16bitBeRGBBitmap(area->x1, area->y1, (uint16_t *)&color_p->full, w, h);
#else
  gfx->draw16bitRGBBitmap(area->x1, area->y1, (uint16_t *)&color_p->full, w, h);
#endif
  lv_disp_flush_ready(disp);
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
  return ft6336TouchRead(Wire, LCD_WIDTH, LCD_HEIGHT, DISPLAY_ROTATION, xs, ys, max);
}

void displayInit() {
  i2cBusRecover(PIN_SENSOR_SDA, PIN_SENSOR_SCL);
  // 400 kHz: every chip on this bus supports it. If the sensors on their
  // cable read errors, lower it (long wires may not cope).
  Wire.begin(PIN_SENSOR_SDA, PIN_SENSOR_SCL, 400000);
  Wire.setTimeOut(I2C_TIMEOUT_MS);
  resetPanel();

  // SPI mode 0: Arduino_GFX 1.6+ drives the ST7796 in mode 3 on ESP32 by
  // default (1.5.5, Waveshare's demo version, did not). With no CS line to
  // frame the transfers, this panel stayed black in mode 3.
  if (!gfx->begin(GFX_NOT_DEFINED, SPI_MODE0)) Serial.println("Display init failed");
  gfx->fillScreen(RGB565_BLACK);
  pinMode(LCD_BL, OUTPUT);
  displaySetBacklight(BACKLIGHT_DEFAULT_PERCENT);

  lv_init();
#if LV_USE_LOG != 0
  lv_log_register_print_cb(lvglPrint);
#endif
  // The draw buffer must be initialised before the driver that uses it.
  lv_disp_draw_buf_init(&drawBuf, buf, NULL, screenWidth * 20);
  static lv_disp_drv_t disp;
  lv_disp_drv_init(&disp);
  disp.hor_res = screenWidth;
  disp.ver_res = screenHeight;
  disp.flush_cb = lvglFlush;
  disp.draw_buf = &drawBuf;
  lv_disp_drv_register(&disp);

  touchInputBegin(BOARD_TOUCH_POLL_MS);
}

#if defined(MOKA_GAMEBOY)
// The games draw into a full-frame canvas (canvasDisplay.cpp), made when one
// starts: 300 KB of PSRAM that MokaBot does not otherwise need (the board
// restarts when the player leaves). The canvas holds the frame in the
// panel's portrait order, so the panel goes back to rotation 0 and the
// canvas turns it, as on the 3.5B. A full frame takes ~60 ms over the 40 MHz
// SPI bus, so fewer frames are shown than on the QSPI boards; the games
// still run at full speed (frames are skipped).
Arduino_Canvas *boardGameCanvas(uint16_t *nativeW, uint16_t *nativeH, uint8_t *rotation) {
  static Arduino_Canvas *canvas = nullptr;
  if (!canvas) {
    canvas = new Arduino_Canvas(LCD_WIDTH, LCD_HEIGHT, gfx, 0, 0, DISPLAY_ROTATION);
    if (!canvas->begin(GFX_SKIP_OUTPUT_BEGIN)) {
      Serial.println("Games: no memory for the screen canvas, restarting");
      delay(100);
      ESP.restart();
    }
    gfx->setRotation(0);
  }
  *nativeW = LCD_WIDTH;
  *nativeH = LCD_HEIGHT;
  *rotation = DISPLAY_ROTATION;
  return canvas;
}
#endif

bool boardBeepBegin() {
  if (!es8311CodecBegin(I2S_BEEP_SAMPLE_RATE, BEEP_VOLUME)) return false;
  return i2sBeepBegin(I2S_BCK_PIN, I2S_LRCK_PIN, I2S_DOUT_PIN, I2S_DIN_PIN, I2S_MCK_PIN, BEEP_AMPLITUDE);
}
void boardBeepConfigure(uint16_t freqHz, uint8_t volumePercent) { i2sBeepConfigure(freqHz, volumePercent); }
void boardBeepTone() { i2sBeepTone(); }
void boardBeepSilence(uint32_t ms) { i2sBeepSilence(ms); }

#endif // BOARD_WAVESHARE_S3_TOUCH_LCD_35

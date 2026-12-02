#if defined(BOARD_WT32_SC01)

// WT32-SC01: what is specific to this board (ST7796 panel driven by
// LovyanGFX, FT6336 touch, passive buzzer). Touch handling and beeps are
// shared (touchInput, beep in this folder).

#include <Arduino.h>
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include <lvgl.h>
#include <Wire.h>
#include "display.hpp"
#include "touchInput.hpp"
#include "ft6336Touch.hpp"
#include "beep.hpp"
#include "boardPins.hpp"
#include "i2cRecover.hpp"

#define WT32_SC01
// #define SD_SUPPORTED // external SPI (SD or others)

#define SPI_HOST_ID SPI2_HOST

// Since SPI bus is shared, only CS PIN required
#define SD_CS   GPIO_NUM_33

// Portrait
#define TFT_WIDTH   320
#define TFT_HEIGHT  480

//#define SD_SUPPORTED

#define TFT_MOSI    GPIO_NUM_13 
#define TFT_MISO    -1  // Set this PIN for using shared SPI option
#define TFT_SCLK    GPIO_NUM_14
#define TFT_DC      GPIO_NUM_21 
#define TFT_CS      GPIO_NUM_15
#define TFT_RST     22

// Touch controller (FT6336, FT5x06 family) on the I2C bus GPIO 18/19, shared
// with the BMP280 and ADS1115 (PIN_SENSOR_SDA/SCL). It is read through Arduino
// Wire like the sensors: a single I2C driver for the whole bus. (LovyanGFX's
// own touch driver programmed the same I2C hardware separately, so its
// transfers and Wire's collided.)

class LGFX : public lgfx::LGFX_Device
{
    // provide an instance that matches the type of panel you want to connect to.
    lgfx::Panel_ST7796 _panel_instance;

    // provide an instance that matches the type of bus to which the panel is connected.
    lgfx::Bus_SPI _bus_instance; // Instances of spi buses

    lgfx::Light_PWM     _light_instance;

public:

  LGFX(void)
  {
    {
      // set up bus control.
      auto cfg = _bus_instance.config(); // gets the structure for bus settings.

      // SPI bus settings
      cfg.spi_host = SPI2_HOST; // Select SPI to use ESP32-S2,C3: SPI2_HOST or SPI3_HOST / ESP32: VSPI_HOST or HSPI_HOST

      //* Due to the ESP-IDF upgrade, the description of VSPI_HOST , HSPI_HOST will be deprecated, so if you get an error, use SPI2_HOST , SPI3_HOST instead.
      cfg.spi_mode = 0;          // Set SPI communication mode (0-3) 
      cfg.freq_write = 40000000;//80000000; // SPI clock on transmission (up to 80MHz, rounded to 80MHz divided by integer)
      cfg.freq_read = 8000000;//16000000;  // SPI clock on reception
      cfg.spi_3wire = true;      // Set true when receiving on the MOSI pin
      cfg.use_lock = false;//true;       // set true if transaction lock is used
 
      //  * With the ESP-IDF version upgrade, SPI_DMA_CH_AUTO (automatic setting) of DMA channels is recommended. 
      cfg.dma_channel = SPI_DMA_CH_AUTO; // Set DMA channel to be used (0=DMA not used / 1=1ch / 2=ch / SPI_DMA_CH_AUTO=Auto setting)

      cfg.pin_sclk = TFT_SCLK; // Set SCLK pin number for SPI
      cfg.pin_mosi = TFT_MOSI; // Set SPI MOSI pin number

      // When using the SPI bus, which is common to the SD card, be sure to set MISO without omitting it.
      cfg.pin_miso = TFT_MISO; // Set THE MSO pin number of spi (-1 = disable)
      cfg.pin_dc = TFT_DC;    // Set THE D/C pin number of SPI (-1 = disable)

      _bus_instance.config(cfg);              // reflects the setting value on the bus.
      _panel_instance.setBus(&_bus_instance); // Set the bus to the panel.
    }

    {
      // set the display panel control.
      auto cfg = _panel_instance.config(); // gets the structure for display panel settings.

      cfg.pin_cs = TFT_CS;    // Pin number to which CS is connected (-1 = disable)
      cfg.pin_rst = TFT_RST;  // Pin number to which RST is connected (-1 = disable)
      cfg.pin_busy = -1;      // Pin number to which BUSY is connected (-1 = disable)

      // the following setting values are set to a general initial value for each panel,
      cfg.panel_width = TFT_WIDTH;    // actual visible width
      cfg.panel_height = TFT_HEIGHT;   // actually visible height
      cfg.offset_x = 0;         // Panel X-direction offset amount
      cfg.offset_y = 0;         // Panel Y offset amount
      cfg.offset_rotation = 0;  // offset of rotational values from 0 to 7 (4 to 7 upside down)
      cfg.dummy_read_pixel = 8; // number of bits in dummy leads before pixel read
      cfg.dummy_read_bits = 1;  // number of bits in dummy leads before reading non-pixel data
      cfg.readable = false;      // set to true if data can be read
      cfg.invert = false;       // set to true if the light and dark of the panel is reversed
      cfg.rgb_order = false;    // set to true if the red and blue of the panel are swapped
      cfg.dlen_16bit = false;   // Set to true for panels that transmit data lengths in 16-bit increments in 16-bit parallel or SPI
      cfg.bus_shared = false;    // Set to true when sharing the bus with sd card (bus control is performed with drawJpgFile, etc.)

      // The following should only be set if the display is misalized by a driver with a variable number of pixels, such as st7735 or ILI9163.
      // cfg.memory_width = 240; //Maximum width supported by driver ICs
      // cfg.memory_height = 320; //Maximum height supported by driver ICs

      _panel_instance.config(cfg);
    }

    {
      auto cfg = _light_instance.config();    

      cfg.pin_bl = 23;//45;              
      cfg.invert = false;           
      cfg.freq   = 44100;           
      cfg.pwm_channel = 7;          

      _light_instance.config(cfg);
      _panel_instance.setLight(&_light_instance);  
    }

    setPanel(&_panel_instance); // Set the panel to be used.
  }
};

static LGFX tft;


// lv debugging can be set in lv_conf.h
#if LV_USE_LOG != 0
static void lvglPrint(const char *buf) {
  Serial.printf(buf);
  Serial.flush();
}
#endif

// LVGL draws straight to the panel (no full-frame canvas: no PSRAM here).
static lv_disp_draw_buf_t drawBuf;
static lv_color_t buf[screenWidth * 10];

static void lvglFlush(lv_disp_drv_t *disp, const lv_area_t *area, lv_color_t *color_p) {
  uint32_t w = (area->x2 - area->x1 + 1);
  uint32_t h = (area->y2 - area->y1 + 1);
  tft.startWrite();
  tft.setAddrWindow(area->x1, area->y1, w, h);
  tft.writePixels((lgfx::rgb565_t *)&color_p->full, w * h);
  tft.endWrite();
  lv_disp_flush_ready(disp);
}

// Touch: FT6336 (shared reader, ft6336Touch.cpp), mapped as LovyanGFX's
// setRotation(3) turns the panel.
int boardTouchRead(int16_t *xs, int16_t *ys, int max) {
  return ft6336TouchRead(Wire, TFT_WIDTH, TFT_HEIGHT, 3, xs, ys, max);
}

// Backlight through LovyanGFX (PWM, 0-255). Default 22 % (the earlier fixed 55).
#define BACKLIGHT_DEFAULT_PERCENT 22

void displaySetBacklight(uint8_t percent) {
  if (percent < BACKLIGHT_MIN_PERCENT) percent = BACKLIGHT_MIN_PERCENT;
  if (percent > 100) percent = 100;
  tft.setBrightness((percent * 255 + 50) / 100);
}

uint8_t displayDefaultBacklight(void) { return BACKLIGHT_DEFAULT_PERCENT; }

void displayInit() {
  // Shared I2C bus (touch + sensors), started before anything uses it;
  // initSensor()'s Wire.begin() then finds it running.
  i2cBusRecover(PIN_SENSOR_SDA, PIN_SENSOR_SCL);
  Wire.begin(PIN_SENSOR_SDA, PIN_SENSOR_SCL);
  Wire.setTimeOut(I2C_TIMEOUT_MS);

  tft.begin();
  tft.setRotation(3);
  displaySetBacklight(BACKLIGHT_DEFAULT_PERCENT);

  lv_init();
#if LV_USE_LOG != 0
  lv_log_register_print_cb(lvglPrint);
#endif
  // The draw buffer must be initialised before the driver that uses it.
  lv_disp_draw_buf_init(&drawBuf, buf, NULL, screenWidth * 10);
  static lv_disp_drv_t disp;
  lv_disp_drv_init(&disp);
  disp.hor_res = screenWidth;
  disp.ver_res = screenHeight;
  disp.flush_cb = lvglFlush;
  disp.draw_buf = &drawBuf;
  lv_disp_drv_register(&disp);

  touchInputBegin(BOARD_TOUCH_POLL_MS);
}

// ---- Beep hooks: passive buzzer on PIN_BUZZER -------------------------------
// The buzzer gets its own LEDC channel and timer (the backlight takes one
// through the same Arduino LEDC manager).
#define BEEP_RESOLUTION     8
#define BEEP_DUTY_MAX       128   // 50 %: the loudest square wave (100 % volume)
// Channel 4 runs on LEDC timer 2, away from the low channels the backlight's
// automatic assignment takes.
#define BEEP_CHANNEL        4

bool boardBeepBegin() {
  if (!ledcAttachChannel(PIN_BUZZER, BEEP_FREQ_HZ, BEEP_RESOLUTION, BEEP_CHANNEL)) {
    Serial.println("Buzzer: PWM setup failed, beep disabled");
    return false;
  }
  ledcWrite(PIN_BUZZER, 0);
  return true;
}

// Volume through the duty cycle: a shorter pulse carries less of the tone
// (the buzzer is louder the closer to 50 %). It grows with the square of the
// volume, as the speaker boards' amplitude.
static uint32_t beepDuty = BEEP_DUTY_MAX;

void boardBeepConfigure(uint16_t freqHz, uint8_t volumePercent) {
  ledcChangeFrequency(PIN_BUZZER, freqHz, BEEP_RESOLUTION);
  uint32_t duty = (uint32_t)BEEP_DUTY_MAX * volumePercent * volumePercent / 10000;
  beepDuty = duty < 1 ? 1 : duty;
}

void boardBeepTone() {
  ledcWrite(PIN_BUZZER, beepDuty);
  vTaskDelay(pdMS_TO_TICKS(BEEP_MS));
  ledcWrite(PIN_BUZZER, 0);
}

void boardBeepSilence(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }

#endif // BOARD_WT32_SC01

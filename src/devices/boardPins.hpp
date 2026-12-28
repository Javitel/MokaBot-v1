#pragma once

// Timeout of each I2C transaction on the shared bus (Arduino default: 50 ms).
#define I2C_TIMEOUT_MS  200

// Moka hardware pins (heater relay, sensor I2C bus) per board, selected with
// the BOARD_* build flag in platformio.ini. Display/touch pins live in the
// board's driver file in this folder.

#if defined(BOARD_WAVESHARE_S3_TOUCH_LCD_35B) || defined(BOARD_WAVESHARE_S3_TOUCH_LCD_35)

// Waveshare ESP32-S3-Touch-LCD-3.5B and 3.5 (same I2C bus and free GPIOs).

// GPIO17 is the camera VSYNC line, free when no camera is attached. The board
// uses GPIO 1-16, 19-21, 38-48 for LCD, I2C, SD, audio, USB and camera.
#define PIN_HEATER      17
// Sensors share the board's I2C bus (also used by touch, IO expander, PMU...).
#define PIN_SENSOR_SDA  8
#define PIN_SENSOR_SCL  7
// Touch poll period (touchInput.cpp). The 3.5B's AXS15231B reports a lifted
// finger only briefly: at 75 ms it was missed between quick taps (3-5 a
// second), which merged into one held press and fired a long press. At
// 400 kHz a poll takes ~0.6 ms, about 3 % of the shared bus. The 3.5's
// FT6336 reports the current state, which 20 ms also catches.
#define BOARD_TOUCH_POLL_MS  20
// micro SD slot: SD_MMC, 1 bit (Waveshare's SD examples for both boards).
#define BOARD_SD_MMC
#define SD_MMC_CLK      11
#define SD_MMC_CMD      10
#define SD_MMC_D0       9

#elif defined(BOARD_JC3248W535)

// Guition JC3248W535. Its connectors: P2 has GPIO 5 (battery divider), 6, 7,
// 15, 16, 46 (strapping pin), 9 and 14; P3 and P4 (QWIIC) both have GPIO 17
// and 18 with 3V3 and GND.
// Heater relay on P2. The pin floats until the firmware starts: with a relay
// module that switches on HIGH, fit a 10 k pull-down to GND so it stays off
// during reset and flashing.
#define PIN_HEATER      14
// Sensors on P3 / P4, a bus of their own: the touch controller's bus
// (GPIO 4 / 8) is not on a connector.
#define PIN_SENSOR_SDA  17
#define PIN_SENSOR_SCL  18
// Touch poll period (touchInput.cpp), as the Waveshare (same controller; the
// touch has a bus of its own here).
#define BOARD_TOUCH_POLL_MS  20
// micro SD slot on its own SPI bus (the display uses QSPI), as the games use it.
#define BOARD_SD_SPI
#define SD_SPI_CS       10
#define SD_SPI_MOSI     11
#define SD_SPI_SCK      12
#define SD_SPI_MISO     13

#elif defined(BOARD_WT32_SC01)

// The heater relay: GPIO 32 on the moka pots built so far, GPIO 2 on the
// WT32 adapter board. Both are switched together, so the same firmware
// drives either. GPIO 2 is a strapping pin: it must not be pulled high while
// the board resets (keep it floating or pulled low there, e.g. the relay
// input's own pull-down), or the ESP32 does not boot from flash.
#define PIN_HEATER      32
#define PIN_HEATER_2    2
// Button beeps: a passive buzzer (driven with PWM at the tone's frequency)
// between this pin and GND. A small piezo can be wired directly; a magnetic
// buzzer (20-40 mA) needs an NPN transistor (1 k to its base) and a diode
// across the buzzer. Not a strapping pin (0, 2, 5, 12, 15) nor input-only
// (34-39); 25 and 27 work too.
#define PIN_BUZZER      26
// Sensors share the touch controller's I2C bus (GPIO 18/19). GPIO 21 / 22
// are the display's DC and reset lines and must not be used for I2C.
#define PIN_SENSOR_SDA  18
#define PIN_SENSOR_SCL  19
// Touch poll period (touchInput.cpp). The FT6336 reports whether a finger is
// down at that moment, so the period must be shorter than the lift between
// quick taps; a read is ~0.8 ms on the bus shared with the sensors.
#define BOARD_TOUCH_POLL_MS  25

#else
#error "No BOARD_* build flag: add the board to boardPins.hpp"
#endif

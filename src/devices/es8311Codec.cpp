#if defined(BOARD_WAVESHARE_S3_TOUCH_LCD_35B) || defined(BOARD_WAVESHARE_S3_TOUCH_LCD_35)

#include "es8311Codec.hpp"
#include <Arduino.h>
#include "es8311.h"

#define MCLK_MULTIPLE 256

bool es8311CodecBegin(uint32_t sampleRate, int volume) {
  es8311_handle_t codec = es8311_create(I2C_NUM_0, ES8311_ADDRRES_0);
  if (!codec) {
    Serial.println("ES8311 not found");
    return false;
  }
  const es8311_clock_config_t clk = {
    false,                          // mclk_inverted
    false,                          // sclk_inverted
    true,                           // mclk_from_mclk_pin
    (int)(sampleRate * MCLK_MULTIPLE),  // mclk_frequency
    (int)sampleRate                 // sample_frequency
  };
  if (es8311_init(codec, &clk, ES8311_RESOLUTION_16, ES8311_RESOLUTION_16) != ESP_OK ||
      es8311_voice_volume_set(codec, volume, NULL) != ESP_OK) {
    Serial.println("ES8311 init failed");
    return false;
  }
  es8311_microphone_config(codec, false);
  return true;
}

#endif

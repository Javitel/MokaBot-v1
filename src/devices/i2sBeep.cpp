#if defined(BOARD_WAVESHARE_S3_TOUCH_LCD_35B) || defined(BOARD_WAVESHARE_S3_TOUCH_LCD_35) || defined(BOARD_JC3248W535)

#include "i2sBeep.hpp"
#include "beep.hpp"
#include <Arduino.h>
#include "ESP_I2S.h"

#define SAMPLE_RATE    I2S_BEEP_SAMPLE_RATE
#define FADE_SAMPLES   80   // 5 ms fade in/out, avoids clicks
#define TONE_SAMPLES   (SAMPLE_RATE * BEEP_MS / 1000)
#define SILENCE_SAMPLES 160 // 10 ms of silence, written repeatedly

static I2SClass i2s;
static int16_t toneBuffer[TONE_SAMPLES * 2];         // interleaved stereo
static int16_t silenceBuffer[SILENCE_SAMPLES * 2];

static int16_t fullAmplitude = 8000;

bool i2sBeepBegin(int bck, int ws, int dout, int din, int mck, int16_t maxAmplitude) {
  fullAmplitude = maxAmplitude;
  i2s.setPins(bck, ws, dout, din, mck);
  if (!i2s.begin(I2S_MODE_STD, SAMPLE_RATE, I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO, I2S_STD_SLOT_BOTH)) {
    Serial.println("I2S init failed");
    return false;
  }
  i2sBeepConfigure(BEEP_FREQ_HZ, BEEP_VOLUME_DEFAULT);
  return true;
}

void i2sBeepConfigure(uint16_t freqHz, uint8_t volumePercent) {
  float level = volumePercent / 100.0f;
  float amplitude = fullAmplitude * level * level;
  // The tone with a short fade in/out, on both channels: a mono amplifier
  // plays one of them, depending on how it is wired.
  for (int n = 0; n < TONE_SAMPLES; n++) {
    float envelope = 1.0f;
    if (n < FADE_SAMPLES) envelope = (float)n / FADE_SAMPLES;
    else if (n > TONE_SAMPLES - FADE_SAMPLES) envelope = (float)(TONE_SAMPLES - n) / FADE_SAMPLES;
    int16_t sample = (int16_t)(amplitude * envelope * sinf(2.0f * PI * freqHz * n / SAMPLE_RATE));
    toneBuffer[2 * n] = sample;
    toneBuffer[2 * n + 1] = sample;
  }
}

void i2sBeepTone() {
  i2s.write((const uint8_t *)toneBuffer, sizeof(toneBuffer));
}

// Real silence on the bus (an idle I2S output may repeat stale samples).
void i2sBeepSilence(uint32_t ms) {
  for (uint32_t done = 0; done < ms; done += 10) {
    i2s.write((const uint8_t *)silenceBuffer, sizeof(silenceBuffer));
  }
}

#endif

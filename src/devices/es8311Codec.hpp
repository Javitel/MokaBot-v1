#pragma once

// ES8311 audio codec of the Waveshare ESP32-S3-Touch-LCD-3.5 and 3.5B, set up
// over I2C (Wire, address 0x18) for playback of 16-bit samples at sampleRate
// with MCLK = 256 x sampleRate from the MCLK pin; microphone off. Call with
// Wire running, before starting I2S. False when the codec is missing or did
// not take the settings.
#include <stdint.h>

bool es8311CodecBegin(uint32_t sampleRate, int volume);

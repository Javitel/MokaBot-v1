#pragma once

// The beep tone over I2S (Waveshare: into its ES8311 codec; JC3248W535:
// into its I2S amplifier). Boards call these from their beep hooks.

#include <stdint.h>

// Sample rate of the tone (the ES8311 boards clock their codec from it).
#define I2S_BEEP_SAMPLE_RATE 16000

// Starts I2S on these pins (din / mck: -1 when unused) at 16 kHz, 16-bit
// stereo, and prepares the tone at this amplitude (of 32767). False on failure.
bool i2sBeepBegin(int bck, int ws, int dout, int din, int mck, int16_t amplitude);
void i2sBeepTone();
void i2sBeepSilence(uint32_t ms);

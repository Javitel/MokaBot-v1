#pragma once

// Key-press beeps, the same on every board (beep.cpp): a 2 kHz tone of
// 40 ms, or two of them 120 ms apart, played by a task so beep() never
// blocks the UI. Each board only says how to make the tone: the Waveshare
// ESP32-S3-Touch-LCD-3.5B through its ES8311 codec and the Guition JC3248W535
// through its I2S amplifier (both with i2sBeep.cpp), the WT32-SC01 through a
// passive buzzer on PIN_BUZZER (PWM). C-compatible so the LVGL UI code can
// call it.

#include <stdint.h>

#define BEEP_FREQ_HZ  2000
#define BEEP_MS       40
#define BEEP_GAP_MS   120   // between the two tones of beepDouble()

#ifdef __cplusplus
extern "C" {
#endif

// Starts the audio output and the beep task; call once after displayInit().
void beepInit(void);
// Non-blocking: queue a single / double beep.
void beep(void);
void beepDouble(void);

#ifdef __cplusplus
}

// Board hooks (beep.cpp calls them from its task).
// Starts the audio output; false when it is not available (no beeps).
bool boardBeepBegin();
// Plays one tone (BEEP_FREQ_HZ for BEEP_MS), returning when it is done.
void boardBeepTone();
// Silence for ms (the gap of beepDouble()).
void boardBeepSilence(uint32_t ms);
#endif

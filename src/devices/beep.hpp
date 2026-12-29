#pragma once

// Key-press beeps, the same on every board (beep.cpp): a 2 kHz tone of
// 40 ms, or two of them 120 ms apart, played by a task so beep() never
// blocks the UI. Each board only says how to make the tone: the Waveshare
// ESP32-S3-Touch-LCD-3.5B through its ES8311 codec and the Guition JC3248W535
// through its I2S amplifier (both with i2sBeep.cpp), the WT32-SC01 through a
// passive buzzer on PIN_BUZZER (PWM). C-compatible so the LVGL UI code can
// call it.

#include <stdint.h>

#define BEEP_FREQ_HZ  2000  // default tone
#define BEEP_MS       40
#define BEEP_GAP_MS   120   // between the two tones of beepDouble()
// Settings (screen settings panel, saved by the UI): tone and volume.
#define BEEP_FREQ_MIN_HZ   500
#define BEEP_FREQ_MAX_HZ   4000
#define BEEP_VOLUME_DEFAULT 70   // %; 0 = silent
#define BEEP_END_GAP_MS    400   // between the two groups of beepBrewEnd()
// Which sounds play (screen: settings, Sound tab; saved by the UI). All on
// by default.
#define BEEP_SOUND_CLICK    (1 << 0)   // taps, and the "not now" double beep
#define BEEP_SOUND_LONG     (1 << 1)   // long presses
#define BEEP_SOUND_PREHEAT  (1 << 2)   // a preheat reached its target
#define BEEP_SOUND_END      (1 << 3)   // a brew or preheat ended by itself
#define BEEP_SOUNDS_ALL     0x0F

#ifdef __cplusplus
extern "C" {
#endif

// Starts the audio output and the beep task; call once after displayInit().
void beepInit(void);
// Non-blocking: queue a single / double beep (a tap; off with
// BEEP_SOUND_CLICK).
void beep(void);
void beepDouble(void);
// A long press: a double beep (BEEP_SOUND_LONG).
void beepLong(void);
// A preheat at its target: three beeps (BEEP_SOUND_PREHEAT).
void beepPreheatReady(void);
// A brew or preheat ended by itself (a stop, a time limit, the end of a
// profile or of manual power): three beeps, twice (BEEP_SOUND_END).
void beepBrewEnd(void);
// The extraction time-limit question: three beeps (BEEP_SOUND_END).
void beepQuestion(void);
// One beep whatever the sounds switched on (the volume and tone sliders).
void beepPreview(void);
// Which sounds play: BEEP_SOUND_* bits.
void beepSetSounds(uint8_t mask);
uint8_t beepGetSounds(void);
// Volume 0-100 % (0: no beeps) and tone BEEP_FREQ_MIN_HZ-BEEP_FREQ_MAX_HZ
// (clamped). Taken by the next beep.
void beepSetVolume(uint8_t percent);
void beepSetFrequency(uint16_t hz);
uint8_t beepGetVolume(void);
uint16_t beepGetFrequency(void);

#ifdef __cplusplus
}

// Board hooks (beep.cpp calls them from its task).
// Starts the audio output; false when it is not available (no beeps).
bool boardBeepBegin();
// Sets the tone's frequency and volume (0-100 %, never 0: silence skips the
// tone instead). Called from the beep task before a tone after a change,
// and once by beepInit() after boardBeepBegin().
void boardBeepConfigure(uint16_t freqHz, uint8_t volumePercent);
// Plays one tone (the configured frequency for BEEP_MS), returning when it is
// done.
void boardBeepTone();
// Silence for ms (the gap of beepDouble()).
void boardBeepSilence(uint32_t ms);
#endif

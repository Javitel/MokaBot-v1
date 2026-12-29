#include "beep.hpp"
#include <Arduino.h>

// Notification bits sent to the beep task.
#define BEEP_SINGLE  (1 << 0)
#define BEEP_DOUBLE  (1 << 1)
#define BEEP_TRIPLE  (1 << 2)
#define BEEP_END     (1 << 3)

static TaskHandle_t beepTask = NULL;
// Settings, written by the UI (other task) and taken by the beep task.
static volatile uint8_t volumePercent = BEEP_VOLUME_DEFAULT;
static volatile uint16_t frequencyHz = BEEP_FREQ_HZ;
static volatile bool settingsChanged = false;
static volatile uint8_t soundsOn = BEEP_SOUNDS_ALL;

// Tones of count, BEEP_GAP_MS apart.
static void tones(int count) {
  for (int k = 0; k < count; k++) {
    if (k) boardBeepSilence(BEEP_GAP_MS);
    boardBeepTone();
  }
}

// Plays the requested beep whenever notified. If several were requested
// before it ran, the longest wins.
static void beepTaskLoop(void *param) {
  uint32_t request;
  while (true) {
    xTaskNotifyWait(0, UINT32_MAX, &request, portMAX_DELAY);
    uint8_t volume = volumePercent;
    if (volume == 0) continue;               // muted
    if (settingsChanged) {
      settingsChanged = false;
      boardBeepConfigure(frequencyHz, volume);
    }
    if (request & BEEP_END) {
      tones(3);
      boardBeepSilence(BEEP_END_GAP_MS);
      tones(3);
    }
    else tones((request & BEEP_TRIPLE) ? 3 : (request & BEEP_DOUBLE) ? 2 : 1);
  }
}

void beepInit(void) {
  if (!boardBeepBegin()) {
    Serial.println("Beep: no audio output, beeps disabled");
    return;
  }
  // The task does not run yet: safe to configure from here.
  boardBeepConfigure(frequencyHz, volumePercent ? volumePercent : BEEP_VOLUME_DEFAULT);
  settingsChanged = false;
  xTaskCreatePinnedToCore(beepTaskLoop, "beep", 2048, NULL, 2, &beepTask, 0);
}

static void request(uint8_t sound, uint32_t bits) {
  if (beepTask && (sound == 0 || (soundsOn & sound))) xTaskNotify(beepTask, bits, eSetBits);
}

void beep(void) { request(BEEP_SOUND_CLICK, BEEP_SINGLE); }
void beepDouble(void) { request(BEEP_SOUND_CLICK, BEEP_DOUBLE); }
void beepLong(void) { request(BEEP_SOUND_LONG, BEEP_DOUBLE); }
void beepPreheatReady(void) { request(BEEP_SOUND_PREHEAT, BEEP_TRIPLE); }
void beepBrewEnd(void) { request(BEEP_SOUND_END, BEEP_END); }
void beepQuestion(void) { request(BEEP_SOUND_END, BEEP_TRIPLE); }
void beepPreview(void) { request(0, BEEP_SINGLE); }
void beepSetSounds(uint8_t mask) { soundsOn = mask & BEEP_SOUNDS_ALL; }
uint8_t beepGetSounds(void) { return soundsOn; }

void beepSetVolume(uint8_t percent) {
  if (percent > 100) percent = 100;
  if (percent != volumePercent) {
    volumePercent = percent;
    settingsChanged = true;
  }
}

void beepSetFrequency(uint16_t hz) {
  if (hz < BEEP_FREQ_MIN_HZ) hz = BEEP_FREQ_MIN_HZ;
  if (hz > BEEP_FREQ_MAX_HZ) hz = BEEP_FREQ_MAX_HZ;
  if (hz != frequencyHz) {
    frequencyHz = hz;
    settingsChanged = true;
  }
}

uint8_t beepGetVolume(void) { return volumePercent; }
uint16_t beepGetFrequency(void) { return frequencyHz; }

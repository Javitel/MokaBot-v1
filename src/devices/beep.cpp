#include "beep.hpp"
#include <Arduino.h>

// Notification bits sent to the beep task.
#define BEEP_SINGLE  (1 << 0)
#define BEEP_DOUBLE  (1 << 1)

static TaskHandle_t beepTask = NULL;
// Settings, written by the UI (other task) and taken by the beep task.
static volatile uint8_t volumePercent = BEEP_VOLUME_DEFAULT;
static volatile uint16_t frequencyHz = BEEP_FREQ_HZ;
static volatile bool settingsChanged = false;

// Plays the requested beep whenever notified. If both were requested before
// it ran, the double beep wins.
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
    boardBeepTone();
    if (request & BEEP_DOUBLE) {
      boardBeepSilence(BEEP_GAP_MS);
      boardBeepTone();
    }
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

void beep(void) {
  if (beepTask) xTaskNotify(beepTask, BEEP_SINGLE, eSetBits);
}

void beepDouble(void) {
  if (beepTask) xTaskNotify(beepTask, BEEP_DOUBLE, eSetBits);
}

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

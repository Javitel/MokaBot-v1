#include "beep.hpp"
#include <Arduino.h>

// Notification bits sent to the beep task.
#define BEEP_SINGLE  (1 << 0)
#define BEEP_DOUBLE  (1 << 1)

static TaskHandle_t beepTask = NULL;

// Plays the requested beep whenever notified. If both were requested before
// it ran, the double beep wins.
static void beepTaskLoop(void *param) {
  uint32_t request;
  while (true) {
    xTaskNotifyWait(0, UINT32_MAX, &request, portMAX_DELAY);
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
  xTaskCreatePinnedToCore(beepTaskLoop, "beep", 2048, NULL, 2, &beepTask, 0);
}

void beep(void) {
  if (beepTask) xTaskNotify(beepTask, BEEP_SINGLE, eSetBits);
}

void beepDouble(void) {
  if (beepTask) xTaskNotify(beepTask, BEEP_DOUBLE, eSetBits);
}

#include "touchInput.hpp"
#include <Arduino.h>
#include <lvgl.h>
#include "taskCores.hpp"

#define TOUCH_QUEUE_LENGTH   16
#define TOUCH_TASK_PRIORITY  8   // above the sensor tasks: short and periodic

typedef struct {
  bool pressed;
  int16_t x;   // screen coordinates
  int16_t y;
} TouchEvent;

// Last state read from the controller (written by the task, read by LVGL's
// callback on the other core).
static volatile bool touchPressed = false;
static volatile int16_t touchX = 0, touchY = 0;
static QueueHandle_t touchQueue = NULL;
static TaskHandle_t touchTask = NULL;
static uint32_t pollPeriodMs = 20;

static void pollTouch() {
  int16_t x[1], y[1];
  int count = boardTouchRead(x, y, 1);
  if (count < 0) return;            // no new data: keep the state
  if (count == 0) { touchPressed = false; return; }
  touchX = x[0];
  touchY = y[0];
  touchPressed = true;
}

// Polls and queues each press / release transition.
static void touchTaskLoop(void *param) {
  bool lastQueued = false;
  TickType_t lastWake = xTaskGetTickCount();
  while (true) {
    pollTouch();
    if (touchPressed != lastQueued) {
      TouchEvent event = { touchPressed, touchX, touchY };
      // Never block the poller; if LVGL falls 16 transitions behind, drop.
      if (xQueueSend(touchQueue, &event, 0) == pdTRUE) lastQueued = touchPressed;
    }
    xTaskDelayUntil(&lastWake, pdMS_TO_TICKS(pollPeriodMs));
  }
}

static void lvglTouchRead(lv_indev_drv_t *driver, lv_indev_data_t *data) {
  // State last handed to LVGL; persists between calls.
  static TouchEvent current = { false, 0, 0 };
  TouchEvent event;
  if (xQueueReceive(touchQueue, &event, 0) == pdTRUE) {
    current = event;
  }
  else if (current.pressed && touchPressed) {
    // No transition pending: follow the finger while it is held.
    current.x = touchX;
    current.y = touchY;
  }
  // More transitions queued (e.g. a whole tap since the last read): have LVGL
  // call again right away so the press and the release are both processed.
  data->continue_reading = uxQueueMessagesWaiting(touchQueue) > 0;
  data->state = current.pressed ? LV_INDEV_STATE_PR : LV_INDEV_STATE_REL;
  // The release keeps the last pressed position, as LVGL expects.
  data->point.x = current.x;
  data->point.y = current.y;
}

void touchInputBegin(uint32_t pollMs) {
  pollPeriodMs = pollMs;
  touchQueue = xQueueCreate(TOUCH_QUEUE_LENGTH, sizeof(TouchEvent));
  static lv_indev_drv_t indev;
  lv_indev_drv_init(&indev);
  indev.type = LV_INDEV_TYPE_POINTER;
  indev.read_cb = lvglTouchRead;
  lv_indev_drv_register(&indev);
  xTaskCreatePinnedToCore(touchTaskLoop, "touch", 3072, NULL, TOUCH_TASK_PRIORITY, &touchTask, CORE_I2C);
}

void touchInputStop() {
  if (touchTask) vTaskSuspend(touchTask);
}

int displayReadTouchPoints(int16_t *xs, int16_t *ys, int max) {
  return boardTouchRead(xs, ys, max);
}

// 50 ms: longer than a stray "lifted" read at the games' 15-20 ms polling,
// shorter than the lift between quick taps (3-5 a second leave 100+ ms).
#define GAME_TOUCH_RELEASE_MS 50
#define GAME_TOUCH_MAX        2

int gameReadTouchPoints(int16_t *xs, int16_t *ys, int max) {
  static int16_t lastX[GAME_TOUCH_MAX], lastY[GAME_TOUCH_MAX];
  static int lastCount = 0;
  static uint32_t fewerSince = 0;      // millis() the lower count started; 0 = none
  if (max > GAME_TOUCH_MAX) max = GAME_TOUCH_MAX;
  int16_t x[GAME_TOUCH_MAX], y[GAME_TOUCH_MAX];
  int count = boardTouchRead(x, y, max);
  if (count < 0) return -1;            // no new data: the caller keeps its state
  if (count < lastCount) {
    uint32_t now = millis();
    if (fewerSince == 0) fewerSince = now | 1;
    if (now - fewerSince < GAME_TOUCH_RELEASE_MS) {
      // Not confirmed yet: the previous fingers are still down.
      for (int k = 0; k < lastCount; k++) { xs[k] = lastX[k]; ys[k] = lastY[k]; }
      return lastCount;
    }
  }
  fewerSince = 0;
  for (int k = 0; k < count; k++) {
    xs[k] = lastX[k] = x[k];
    ys[k] = lastY[k] = y[k];
  }
  lastCount = count;
  return count;
}

#include <Arduino.h>
#include <stdarg.h>
#include <Preferences.h>
#include "logic/brewLog.hpp"
#include "logic/moka.hpp"
#include "logic/ota.hpp"
#include "logic/prefsLock.hpp"
#include "logic/pressureSensor.hpp"
#include "devices/boardPins.hpp"
#include "taskCores.hpp"

#if defined(BOARD_SD_MMC)
#include <SD_MMC.h>
#elif defined(BOARD_SD_SPI)
#include <SPI.h>
#include <SD.h>
#endif

#ifndef FIRMWARE_VERSION
#define FIRMWARE_VERSION "dev"
#endif

#if defined(BOARD_SD_MMC) || defined(BOARD_SD_SPI)
#define BREW_LOG_CARD 1
#endif

#define BREW_LOG_LINE      256      // longest line kept (longer ones are cut)

#ifndef BREW_LOG_CARD

void brewLogStart(void) {}
void brewLogReleaseCard(void) {}
bool brewLogHasSlot(void) { return false; }
fs::FS *brewLogCardBegin(void) { return nullptr; }
void brewLogCardEnd(void) {}
uint64_t brewLogCardTotal(void) { return 0; }
uint64_t brewLogCardFree(void) { return 0; }
const char *brewLogCurrentFile(void) { return ""; }
void brewLogf(const char *fmt, ...) {
  char line[BREW_LOG_LINE];
  va_list args;
  va_start(args, fmt);
  vsnprintf(line, sizeof(line), fmt, args);
  va_end(args);
  Serial.print(line);
}

#else

#define BREW_LOG_DIR       "/mokabot"
#define BREW_LOG_RING      (32 * 1024)   // lines waiting for the card (PSRAM)
#define BREW_LOG_CHUNK     2048          // bytes written per card write
#define BREW_LOG_FLUSH_MS  5000          // how often the lines go to the card
#define BREW_LOG_UNPLUG_MS 3000          // probe disconnected this long: pot unplugged
#define SD_SPI_HZ          20000000
// Free space a brew needs: a long one (preheat and extraction, 15 min) writes
// about 250 kB. With less, the brew is not saved.
#define BREW_LOG_MIN_FREE  (1024 * 1024)

// Lines from brewLogf() waiting for the writer task. Written from any task
// under ringLock; the writer drains them. Full: new lines are dropped (and
// counted) until the writer catches up.
static char *ring = nullptr;
static size_t ringHead = 0, ringTail = 0;   // write / read positions
static uint32_t ringDropped = 0;
static portMUX_TYPE ringLock = portMUX_INITIALIZER_UNLOCKED;
// The card: held by the writer task while it uses it, by brewLogReleaseCard()
// to take it away.
static SemaphoreHandle_t cardLock = nullptr;

static bool mounted = false;
static bool fileOpen = false;               // a brew file is being written
static char filePath[48];
static int fileNumber = 0;
static bool flagged = false;

#if defined(BOARD_SD_MMC)
static fs::FS &card = SD_MMC;
static bool mountCard() {
  SD_MMC.setPins(SD_MMC_CLK, SD_MMC_CMD, SD_MMC_D0);
  // 1-bit mode, no formatting.
  return SD_MMC.begin("/sdcard", true, false);
}
static void unmountCard() { SD_MMC.end(); }
static uint64_t freeBytes() { return SD_MMC.totalBytes() - SD_MMC.usedBytes(); }
static uint64_t totalBytes() { return SD_MMC.totalBytes(); }
#else
static SPIClass sdSpi(HSPI);
static fs::FS &card = SD;
static bool mountCard() {
  sdSpi.begin(SD_SPI_SCK, SD_SPI_MISO, SD_SPI_MOSI, SD_SPI_CS);
  if (SD.begin(SD_SPI_CS, sdSpi, SD_SPI_HZ)) return true;
  sdSpi.end();
  return false;
}
static void unmountCard() { SD.end(); sdSpi.end(); }
static uint64_t freeBytes() { return SD.totalBytes() - SD.usedBytes(); }
static uint64_t totalBytes() { return SD.totalBytes(); }
#endif

static size_t ringUsed() {
  return (ringHead + BREW_LOG_RING - ringTail) % BREW_LOG_RING;
}

void brewLogf(const char *fmt, ...) {
  char line[BREW_LOG_LINE];
  va_list args;
  va_start(args, fmt);
  int length = vsnprintf(line, sizeof(line), fmt, args);
  va_end(args);
  Serial.print(line);
  if (!ring || length <= 0) return;
  if (length >= (int)sizeof(line)) length = sizeof(line) - 1;
  portENTER_CRITICAL(&ringLock);
  if (BREW_LOG_RING - 1 - ringUsed() < (size_t)length) {
    ringDropped++;
  } else {
    for (int k = 0; k < length; k++) {
      ring[ringHead] = line[k];
      ringHead = (ringHead + 1) % BREW_LOG_RING;
    }
  }
  portEXIT_CRITICAL(&ringLock);
}

// Takes up to size bytes of waiting lines.
static size_t ringTake(char *out, size_t size) {
  portENTER_CRITICAL(&ringLock);
  size_t n = ringUsed();
  if (n > size) n = size;
  for (size_t k = 0; k < n; k++) {
    out[k] = ring[ringTail];
    ringTail = (ringTail + 1) % BREW_LOG_RING;
  }
  portEXIT_CRITICAL(&ringLock);
  return n;
}

static void ringDiscard() {
  portENTER_CRITICAL(&ringLock);
  ringTail = ringHead;
  ringDropped = 0;
  portEXIT_CRITICAL(&ringLock);
}

// Appends the waiting lines to the brew file. False when the card failed.
static bool flushToFile() {
  static char chunk[BREW_LOG_CHUNK];
  File file = card.open(filePath, FILE_APPEND);
  if (!file) return false;
  bool ok = true;
  size_t n;
  while ((n = ringTake(chunk, sizeof(chunk))) > 0) {
    if (file.write((const uint8_t *)chunk, n) != n) { ok = false; break; }
  }
  uint32_t dropped;
  portENTER_CRITICAL(&ringLock);
  dropped = ringDropped;
  ringDropped = 0;
  portEXIT_CRITICAL(&ringLock);
  if (ok && dropped) file.printf("# %lu lines lost (card too slow)\n", (unsigned long)dropped);
  file.close();
  return ok;
}

static const char *stopName(int reason) {
  switch (reason) {
    case BREW_STOP_OVERSHOOT: return "overshoot";
    case BREW_STOP_LOW_WATER: return "low water";
    case BREW_STOP_PREHEAT_TIME: return "preheat time limit";
    case BREW_STOP_BREW_TIME: return "extraction time limit";
    default: return "none";
  }
}

// The next free file number (kept in Preferences, and past any file already
// on the card, e.g. a card used on another board).
static int nextFileNumber() {
  Preferences prefs;
  prefsLock();
  prefs.begin("brewlog", false);
  int number = prefs.getInt("next", 1);
  char path[48], flaggedPath[48];
  for (int tries = 0; tries < 10000; tries++, number++) {
    snprintf(path, sizeof(path), BREW_LOG_DIR "/brew-%04d.log", number);
    snprintf(flaggedPath, sizeof(flaggedPath), BREW_LOG_DIR "/brew-%04d-flagged.log", number);
    if (!card.exists(path) && !card.exists(flaggedPath)) break;
  }
  prefs.putInt("next", number + 1);
  prefs.end();
  prefsUnlock();
  return number;
}

static void writeHeader(int status) {
  File file = card.open(filePath, FILE_WRITE);
  if (!file) return;
  double pid[6];
  getPID(pid);
  file.printf("# MokaBot brew log %04d, firmware %s, board %s, started at %lu ms (status %d)\n",
              fileNumber, FIRMWARE_VERSION, otaFirmwareFile(), (unsigned long)millis(), status);
  file.printf("# settings: P %.3f, I %.6f, D %.3f, heater power %.0f %%, boiling point %.2f C, "
              "ambient %.4f bar, room %.1f C\n",
              pid[0], pid[1], pid[2], getHeaterPower(), getBoilingPointNow(),
              getCurrentPressure() / 100000.0, getAmbientTemp());
  file.printf("# stops: overshoot %s (%.1f C, %.0f s window), low water %s (hold %.0f s, below %.1f C), "
              "time limits preheat %.0f min, extraction %.0f min\n",
              getOvershootStop() ? "on" : "off", getOvershootMargin(), getOvershootSeconds(),
              getLowWaterStop() ? "on" : "off", getLowWaterHold(), getLowWaterBelow(),
              getPreheatLimit(), getBrewLimit());
  file.print("# PIDLOG,ms,status,temp,target,output,P share ms,I share ms,room,P,I,D,integral paused,"
             "rate C/s,accel C/s2,lead C\n");
  file.print("# WATERLOG,ms,status,temp,target,rate C/s,duty,a,b,a0,a/a0,windows\n");
  file.print("# STATUS,ms,from,to (0 OFF, 1 preheat, 2 extraction, 3 manual power, 4 PID calibration)\n");
  file.close();
}

// Opens a new brew file. False without a card.
static bool openFile(int status) {
  if (!mounted) {
    mounted = mountCard();
    if (!mounted) {
      Serial.println("Brew log: no SD card, this brew is not saved");
      return false;
    }
  }
  uint64_t free = freeBytes();
  if (free < BREW_LOG_MIN_FREE) {
    Serial.printf("Brew log: SD card full (%llu kB free), this brew is not saved\n",
                  (unsigned long long)(free / 1024));
    unmountCard();
    mounted = false;
    return false;
  }
  if (!card.exists(BREW_LOG_DIR)) card.mkdir(BREW_LOG_DIR);
  fileNumber = nextFileNumber();
  snprintf(filePath, sizeof(filePath), BREW_LOG_DIR "/brew-%04d.log", fileNumber);
  writeHeader(status);
  if (!card.exists(filePath)) {
    Serial.printf("Brew log: can't write %s\n", filePath);
    unmountCard();
    mounted = false;
    return false;
  }
  fileOpen = true;
  flagged = false;
  Serial.printf("Brew log: saving this brew to %s\n", filePath);
  return true;
}

static void closeFile(const char *why) {
  if (fileOpen) {
    brewLogf("END,%lu,%s%s\n", (unsigned long)millis(), why, flagged ? ", flagged" : "");
    flushToFile();
    if (flagged) {
      char flaggedPath[48];
      snprintf(flaggedPath, sizeof(flaggedPath), BREW_LOG_DIR "/brew-%04d-flagged.log", fileNumber);
      if (card.rename(filePath, flaggedPath)) strlcpy(filePath, flaggedPath, sizeof(filePath));
    }
    Serial.printf("Brew log: saved %s\n", filePath);
    fileOpen = false;
  }
  if (mounted) {
    unmountCard();
    mounted = false;
  }
}

void brewLogReleaseCard(void) {
  if (!cardLock) return;
  xSemaphoreTake(cardLock, portMAX_DELAY);
  closeFile("card released");
  ringDiscard();
  xSemaphoreGive(cardLock);
}

bool brewLogHasSlot(void) { return true; }

fs::FS *brewLogCardBegin(void) {
  if (!cardLock) return nullptr;
  xSemaphoreTake(cardLock, portMAX_DELAY);
  if (!mounted) mounted = mountCard();
  if (!mounted) {
    xSemaphoreGive(cardLock);
    return nullptr;
  }
  return &card;
}

void brewLogCardEnd(void) {
  if (mounted && !fileOpen) {
    unmountCard();
    mounted = false;
  }
  xSemaphoreGive(cardLock);
}

uint64_t brewLogCardTotal(void) { return totalBytes(); }
uint64_t brewLogCardFree(void) { return freeBytes(); }
const char *brewLogCurrentFile(void) { return fileOpen ? filePath : ""; }

static void writerTask(void *param) {
  int lastStatus = 0;
  int autoStop = BREW_STOP_NONE;   // the last extraction ended by itself (until unplugged)
  uint32_t offSince = 0, unpluggedSince = 0, lastFlush = 0;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(1000));
    uint32_t now = millis();
    int status = getMokaStatus();
    float temp = getCurrentTemp();
    xSemaphoreTake(cardLock, portMAX_DELAY);
    // A brew starts when the moka leaves OFF (not the PID calibration).
    // The lines of the last second are still waiting (see below) and go in.
    if (!fileOpen && lastStatus == 0 && status != 0 && status != 4) {
      if (openFile(status)) {
        autoStop = BREW_STOP_NONE;
        offSince = unpluggedSince = 0;
        lastFlush = now;
        brewLogf("STATUS,%lu,0,%d\n", (unsigned long)now, status);
      }
    }
    if (!fileOpen) {
      ringDiscard();   // no brew file: keeps only the last second's lines
    } else {
      bool unplugged = temp < -100;
      if (unplugged) {
        if (unpluggedSince == 0) unpluggedSince = now | 1;
        autoStop = BREW_STOP_NONE;
      } else {
        unpluggedSince = 0;
      }
      if (status != lastStatus) {
        brewLogf("STATUS,%lu,%d,%d\n", (unsigned long)now, lastStatus, status);
        if (lastStatus == 2 && status == 0) {
          int reason = getBrewStopReason();
          if (reason == BREW_STOP_OVERSHOOT || reason == BREW_STOP_LOW_WATER) autoStop = reason;
        }
        if (status == 2 && autoStop != BREW_STOP_NONE) {
          flagged = true;
          brewLogf("FLAG,%lu,extraction started again after the %s stop without unplugging the pot\n",
                   (unsigned long)now, stopName(autoStop));
          autoStop = BREW_STOP_NONE;
        }
        offSince = status == 0 ? (now | 1) : 0;
      }
      if (now - lastFlush >= BREW_LOG_FLUSH_MS) {
        lastFlush = now;
        if (!flushToFile()) {
          Serial.printf("Brew log: writing %s failed (card full or removed), the rest of this brew is not saved\n", filePath);
          fileOpen = false;
          closeFile("write failed");
        }
      }
      if (fileOpen && status == 0) {
        if (unpluggedSince && now - unpluggedSince >= BREW_LOG_UNPLUG_MS) closeFile("pot unplugged");
        else if (offSince && now - offSince >= BREW_LOG_IDLE_MINUTES * 60000UL) closeFile("idle");
      }
    }
    lastStatus = status;
    xSemaphoreGive(cardLock);
  }
}

void brewLogStart(void) {
  ring = (char *)heap_caps_malloc(BREW_LOG_RING, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!ring) {
    Serial.println("Brew log: no memory, brews are not saved");
    return;
  }
  cardLock = xSemaphoreCreateMutex();
  // Low priority, on the core without the I2C bus: card writes take a while.
  xTaskCreatePinnedToCore(writerTask, "brewLog", 4096, NULL, 1, NULL, CORE_UI);
}

#endif

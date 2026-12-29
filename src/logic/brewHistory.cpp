#include "brewHistory.hpp"
#include "devices/beep.hpp"
#include "logic/moka.hpp"
#include "logic/pressureSensor.hpp"
#include "taskCores.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <SPIFFS.h>
#include <math.h>

#define BREW_HISTORY_CAPACITY    900   // 15 min at one sample per second
#define BREW_HISTORY_PERIOD_MS   1000
#define STATUS_BREWING           2
#define STATUS_MANUAL_POWER      3

// Compact sample: 12 bytes, 900 samples ~ 11 KB.
#define DUTY_UNKNOWN 255
typedef struct {
  uint16_t seconds;        // since the session started
  int16_t  tempDeci;       // 0.1 C; INT16_MIN = no valid reading
  uint16_t pressureMbar;   // 0 = not recorded (manual power)
  int16_t  targetDeci;     // PID target, 0.1 C; INT16_MIN = none (manual power)
  uint8_t  duty;           // heater on-time, %; DUTY_UNKNOWN = not recorded
  uint8_t  gainTenths;     // water gain ratio (see getWaterGainRatio) x10; 0 = unknown
  // Pressure the target produces over the ambient pressure (mbar): the
  // vapour pressure at the target temperature minus the ambient one; below
  // the boiling point negative. INT16_MIN = none (manual power, older files).
  // A profile is replayed from these, so its brew follows the same pressure
  // over ambient at any altitude or weather.
  int16_t  targetOverMbar;
} BrewSample;
// Saved in files as it is: the layout must not depend on the compiler.
static_assert(sizeof(BrewSample) == 12, "BrewSample is written to the slot files");
// Saved slots written before duty and gain were recorded: the first 8 bytes;
// before the target over-pressure: the first 10.
#define SAMPLE_V1_SIZE 8
#define SAMPLE_V2_SIZE 10

// ---- Boiling point and vapour pressure ----
// Clausius-Clapeyron from the calibrated boiling point, as pressureSensor.cpp
// (getBoilingTemp / getPressureByTemp): water's heat of vaporisation over R.
#define VAPORISATION_OVER_R (40700.0 / 8.3145)

// Ambient pressure (bar); the calibration's when there is no valid reading.
static double ambientBar(){
  float pressure = getCurrentPressure();
  return pressure > 0 ? pressure / 100000.0 : getCalibratedPressure();
}

// Vapour pressure of water (bar) at tempC.
static double vapourBar(double tempC){
  return getCalibratedPressure() *
         exp(VAPORISATION_OVER_R * (1.0 / (getCalibratedTemp() + 273.15) - 1.0 / (tempC + 273.15)));
}

// Temperature (C) whose vapour pressure is bar: the boiling point at bar.
static double vapourTemp(double bar){
  return getBoilingTemp(bar);
}

static double boilingPointNow(){
  return vapourTemp(ambientBar());
}

static BrewSample samples[BREW_HISTORY_CAPACITY];
static long totalSamples = 0;    // samples recorded this session (index of the next one)
static long sessionId = 0;       // incremented at each new session
static int sessionMode = 0;      // 2 or 3 (0 before the first session)
static bool sessionActive = false;
static uint32_t sessionStartMs = 0;
static uint8_t sessionPower = 0;                 // manual power percentage
static int16_t sessionBoilingDeci = INT16_MIN;   // boiling point when the session started, 0.1 C
static int sessionProfile = -1;                  // slot index the session replays, -1 = none
static SemaphoreHandle_t historyMutex = NULL;

// ---- Saved brew slots ----
// One file per slot in the SPIFFS partition (unused since the web pages are
// embedded in the firmware; NVS is too small for three brews):
//   SlotHeader + SlotExtra + count x BrewSample
// Older files: "MKB1" with 8-byte samples (no duty and gain), "MKB2" with
// 10-byte ones (no target over-pressure); neither has SlotExtra, and they
// are replayed from their absolute temperatures. "MKB3": samples as now,
// SlotExtraV3 (no adjustment).
#define BREW_SLOT_MAGIC_V1 0x31424B4D   // "MKB1"
#define BREW_SLOT_MAGIC_V2 0x32424B4D   // "MKB2"
#define BREW_SLOT_MAGIC_V3 0x33424B4D   // "MKB3": SlotExtraV3 (no adjustment)
#define BREW_SLOT_MAGIC    0x34424B4D   // "MKB4"
#define BREW_SLOT_FIRST 'A'
#define BREW_SLOT_LAST  'C'

typedef struct {
  uint32_t magic;
  uint8_t  mode;       // 2 extraction, 3 manual power
  uint8_t  power;      // manual power percentage, or the heater power of an
                       // extraction (0 = not recorded, older files)
  uint16_t count;      // samples that follow
} SlotHeader;

// After the header in "MKB3" files (firmware before profile adjustments).
typedef struct {
  int16_t  preheatDeltaDeci;
  uint16_t reserved;
  char     name[BREW_NAME_SIZE];
} SlotExtraV3;

// After the header in "MKB4" files.
typedef struct {
  // How far below the boiling point the brew started (its preheat), 0.1 C:
  // replayed at the boiling point of the day minus this. INT16_MIN = unknown.
  int16_t  preheatDeltaDeci;
  // Adjustment saved with the profile (see brewHistoryAdjustSlot): every
  // target and the preheat shifted by this (0.1 C), and the heater power of
  // the replay (%, 0 = as recorded).
  int16_t  offsetDeci;
  uint8_t  heaterPower;
  uint8_t  reserved[3];
  char     name[BREW_NAME_SIZE];   // given by the user (UTF-8, NUL-terminated), "" = none
} SlotExtra;
static_assert(sizeof(SlotExtra) == 32, "SlotExtra is written to the slot files");

// Limits of a profile adjustment.
#define ADJUST_OFFSET_MAX_DECI 50    // +-5 C
#define ADJUST_POWER_MIN       50    // %

// Curves of the saved brews for the screen (see brewSlotCurve): one point
// per 1/(BREW_CURVE_POINTS - 1) of the duration. Target: over-pressure
// (mbar) or, for older files, temperature (0.1 C); temperature 0.1 C;
// INT16_MIN = none.
static int16_t curveTarget[BREW_SLOT_LAST - BREW_SLOT_FIRST + 1][BREW_CURVE_POINTS];
static int16_t curveTemp[BREW_SLOT_LAST - BREW_SLOT_FIRST + 1][BREW_CURVE_POINTS];

// "This brew only" adjustment of one profile, used by its next replay.
static int onceSlot = -1;
static int16_t onceOffsetDeci = 0;
static uint8_t onceHeaterPower = 0;

static bool slotsFsReady = false;
// Names of the saved brews, cached like slotInfo (UI, JSON).
static char slotNames[BREW_SLOT_LAST - BREW_SLOT_FIRST + 1][BREW_NAME_SIZE];

// What each slot holds, cached for the UI (see refreshSlotInfo()).
typedef struct {
  bool     present;
  uint16_t seconds;
  uint8_t  mode;
  uint8_t  power;
  int16_t  preheatDeci;   // temperature of the first sample, 0.1 C; INT16_MIN = none
  int16_t  preheatDeltaDeci;   // below the boiling point (SlotExtra); INT16_MIN = none
  // Highest extraction target: its over-pressure (mbar), or for older files
  // the temperature (0.1 C); INT16_MIN = none (manual power, unknown).
  int16_t  peakOverMbar;
  int16_t  peakTargetDeci;
  int16_t  offsetDeci;         // saved adjustment (SlotExtra)
  uint8_t  heaterPower;
  bool     curveOver;          // curveTarget holds over-pressures
} SlotInfo;
static volatile SlotInfo slotInfo[BREW_SLOT_LAST - BREW_SLOT_FIRST + 1];

static bool readSlotInfo(char slot, SlotInfo *info, char *nameOut);
static void refreshSlotInfo();
static bool mountSlotsFs(bool formatIfNeeded);
static BrewSlotResult writeSlotFile(char slot, int mode, uint8_t power, const SlotExtra *extra,
                                    const BrewSample *data, long count);

// A brew name as stored: control characters dropped, surrounding spaces
// trimmed, cut to BREW_NAME_SIZE - 1 bytes without splitting a UTF-8
// character. NULL = "".
static void cleanName(const char *in, char out[BREW_NAME_SIZE]){
  size_t n = 0;
  if(in){
    while(*in == ' ') in++;
    for(; *in && n < BREW_NAME_SIZE - 1; in++){
      unsigned char c = (unsigned char)*in;
      if(c < 0x20 || c == 0x7F) continue;
      out[n++] = (char)c;
    }
  }
  // Do not end inside a multi-byte character.
  while(n > 0 && ((unsigned char)out[n - 1] & 0x80)){
    size_t start = n - 1;
    while(start > 0 && ((unsigned char)out[start] & 0xC0) == 0x80) start--;
    unsigned char lead = (unsigned char)out[start];
    size_t need = lead >= 0xF0 ? 4 : lead >= 0xE0 ? 3 : lead >= 0xC0 ? 2 : 1;
    if(n - start >= need) break;
    n = start;
  }
  while(n > 0 && out[n - 1] == ' ') n--;
  out[n] = '\0';
}

// Appends text as a JSON string (quoted, escaped).
static void appendJsonString(String &json, const char *text){
  json += '"';
  for(const char *c = text; *c; c++){
    if(*c == '"' || *c == '\\'){ json += '\\'; json += *c; }
    else if((unsigned char)*c < 0x20){
      char escaped[8];
      snprintf(escaped, sizeof(escaped), "\\u%04x", (unsigned char)*c);
      json += escaped;
    }
    else json += *c;
  }
  json += '"';
}

// ---- Profile playback ----
// A saved brew replayed from the profile page: an extraction follows the
// saved PID target second by second, manual power runs at the saved
// percentage; both stop at the saved duration (or when the status changes).
static bool playing = false;
static int playMode = 0;
static int playSeconds = 0;          // saved duration
// Per second of an extraction: the target over-pressure (mbar), or for
// older files the absolute target (0.1 C).
static int16_t *playTargets = NULL;
static bool playOverPressure = false;
static float playOffset = 0;         // adjustment of this replay (C)
static uint32_t playStartMs = 0;
static int playSlot = -1;            // slot index being replayed

// Target (C) of a profile second: the temperature whose vapour pressure is
// today's ambient plus the saved over-pressure, rounded to 0.1 C; an older
// file's absolute target as it is.
static float profileTarget(int16_t value, bool overPressure){
  if(!overPressure) return value / 10.0;
  return roundf(vapourTemp(ambientBar() + value / 1000.0) * 10) / 10.0;
}

// Over-pressure (mbar) that a target (0.1 C) produces at the ambient pressure
// now; INT16_MIN when there is no target.
static int16_t targetOverPressure(int16_t targetDeci){
  if(targetDeci == INT16_MIN) return INT16_MIN;
  double mbar = (vapourBar(targetDeci / 10.0) - ambientBar()) * 1000.0;
  if(isnan(mbar)) return INT16_MIN;
  return (int16_t)lround(fmax(-32000.0, fmin(32000.0, mbar)));
}

static void stopPlayback(){
  playing = false;
  free(playTargets);
  playTargets = NULL;
}

// Called every second by the history task, with the lock held.
static void updatePlayback(int status){
  if(!playing) return;
  // Switched off, over-temperature, cut-off, another mode...
  if(status != playMode){
    stopPlayback();
    return;
  }
  int elapsed = (millis() - playStartMs) / 1000;
  if(elapsed > playSeconds){
    stopPlayback();
    setMokaStatus(0);
    beepBrewEnd();
    return;
  }
  if(playMode == STATUS_BREWING) setProfileTarget(profileTarget(playTargets[elapsed], playOverPressure) + playOffset);
}

float brewInternalPressure(void){
  if(!isnan(getCurrentTemp())){
    return getPressureByTemp(getCurrentTemp(), getCurrentPressure());
  }
  return getCurrentPressure() / 100000;
}

static void recordSample(int status){
  float temp = getCurrentTemp();
  BrewSample sample;
  sample.seconds = (uint16_t)((millis() - sessionStartMs) / 1000);
  sample.tempDeci = (isnan(temp) || temp <= -127.0) ? INT16_MIN : (int16_t)lroundf(temp * 10);
  sample.pressureMbar = 0;
  sample.targetDeci = INT16_MIN;
  sample.targetOverMbar = INT16_MIN;
  sample.duty = (uint8_t)lroundf(getHeaterDuty() * 100);
  float ratio = getWaterGainRatio();
  sample.gainTenths = (isnan(ratio) || ratio <= 0) ? 0 : (uint8_t)min(255L, lroundf(ratio * 10));
  if(status == STATUS_BREWING){
    float pressure = brewInternalPressure();
    if(!isnan(pressure) && pressure > 0) sample.pressureMbar = (uint16_t)lroundf(pressure * 1000);
    // Manual power has no PID, so only extractions record a target.
    sample.targetDeci = (int16_t)lroundf(getPidTarget() * 10);
    sample.targetOverMbar = targetOverPressure(sample.targetDeci);
  }
  samples[totalSamples % BREW_HISTORY_CAPACITY] = sample;
  totalSamples++;
}

static void historyTask(void *param){
  TickType_t lastWake = xTaskGetTickCount();
  int lastStatus = 0;
  while(true){
    // Status read with the lock held: brewProfileStart() changes it under
    // the same lock.
    xSemaphoreTake(historyMutex, portMAX_DELAY);
    int status = getMokaStatus();
    bool recording = (status == STATUS_BREWING || status == STATUS_MANUAL_POWER);
    if(recording && status != lastStatus){
      // New extraction or manual run: clear the previous history and start
      // a fresh one (the last brew stays available until then).
      sessionId++;
      sessionMode = status;
      totalSamples = 0;
      sessionStartMs = millis();
      // Saved with the brew, for replaying it as a profile: the manual power
      // percentage, or the heater power the extraction ran with.
      sessionPower = (uint8_t)lround(status == STATUS_MANUAL_POWER ? getManualPower() : getActiveHeaterPower());
      // The preheat is saved relative to it (see SlotExtra).
      double boiling = boilingPointNow();
      sessionBoilingDeci = isnan(boiling) ? INT16_MIN : (int16_t)lround(boiling * 10);
      // The brew page draws the replayed profile under this session.
      sessionProfile = playing ? playSlot : -1;
    }
    sessionActive = recording;
    if(recording) recordSample(status);
    updatePlayback(status);
    xSemaphoreGive(historyMutex);

    lastStatus = status;
    xTaskDelayUntil(&lastWake, pdMS_TO_TICKS(BREW_HISTORY_PERIOD_MS));
  }
}

void brewHistoryStart(void){
  if(historyMutex != NULL) return;
  historyMutex = xSemaphoreCreateMutex();
  // Mounted (formatted on a new or erased board) here, on the caller's stack
  // (setup(): Arduino's 8 KB loop task): formatting from the 3 KB history task
  // overflowed its stack and the board rebooted in a loop until a SPIFFS
  // image was flashed. Then read what the saved slots hold.
  mountSlotsFs(true);
  refreshSlotInfo();
  // No I2C: only reads values the sensor tasks already keep.
  xTaskCreatePinnedToCore(historyTask, "history", 3072, NULL, 3, NULL, CORE_UI);
}

// Mounts SPIFFS; formatIfNeeded formats it when it cannot be mounted (never
// formatted, or corrupted), which can take a few seconds once.
static bool mountSlotsFs(bool formatIfNeeded){
  if(!slotsFsReady){
    slotsFsReady = SPIFFS.begin(formatIfNeeded);
    if(!slotsFsReady) Serial.println("Brew history: SPIFFS not mounted, saved brews unavailable");
  }
  return slotsFsReady;
}

// Later uses (web server, UI) never format: only brewHistoryStart() does, on
// a stack large enough for it.
static bool ensureSlotsFs(){
  return mountSlotsFs(false);
}

static void slotPath(char slot, char *path, size_t size){
  snprintf(path, size, "/brew%c.bin", slot);
}

BrewSlotResult brewHistorySaveSlot(char slot, const char *name){
  slot = toupper((unsigned char)slot);
  if(slot < BREW_SLOT_FIRST || slot > BREW_SLOT_LAST) return BREW_SLOT_INVALID;
  if(getMokaStatus() != 0) return BREW_SLOT_NOT_OFF;
  if(historyMutex == NULL) return BREW_SLOT_EMPTY;

  // Copy the recorded samples under the lock, write the file without it.
  xSemaphoreTake(historyMutex, portMAX_DELAY);
  long oldest = totalSamples > BREW_HISTORY_CAPACITY ? totalSamples - BREW_HISTORY_CAPACITY : 0;
  long count = totalSamples - oldest;
  int mode = sessionMode;
  uint8_t power = sessionPower;
  int16_t boilingDeci = sessionBoilingDeci;
  BrewSample *copy = NULL;
  if(count > 0 && mode != 0){
    copy = (BrewSample *)malloc(count * sizeof(BrewSample));
    if(copy){
      for(long k = 0; k < count; k++) copy[k] = samples[(oldest + k) % BREW_HISTORY_CAPACITY];
    }
  }
  xSemaphoreGive(historyMutex);

  if(count <= 0 || mode == 0) return BREW_SLOT_EMPTY;
  if(!copy) return BREW_SLOT_FS_ERROR;
  // The preheat as the distance below the boiling point: the temperature the
  // brew started at (first sample) against the boiling point then.
  int16_t preheatDelta = (boilingDeci != INT16_MIN && copy[0].tempDeci != INT16_MIN)
                         ? (int16_t)(boilingDeci - copy[0].tempDeci) : INT16_MIN;
  SlotExtra extra = { preheatDelta, 0, 0, { 0, 0, 0 }, "" };
  cleanName(name, extra.name);
  BrewSlotResult result = writeSlotFile(slot, mode, power, &extra, copy, count);
  free(copy);
  return result;
}

// Writes a slot file (overwriting it) and refreshes the cached slot info.
static BrewSlotResult writeSlotFile(char slot, int mode, uint8_t power, const SlotExtra *extra,
                                    const BrewSample *data, long count){
  if(!ensureSlotsFs()) return BREW_SLOT_FS_ERROR;
  char path[16];
  slotPath(slot, path, sizeof(path));
  File file = SPIFFS.open(path, FILE_WRITE);
  bool ok = (bool)file;
  if(ok){
    SlotHeader header = { BREW_SLOT_MAGIC, (uint8_t)mode, power, (uint16_t)count };
    size_t dataSize = count * sizeof(BrewSample);
    ok = file.write((const uint8_t *)&header, sizeof(header)) == sizeof(header) &&
         file.write((const uint8_t *)extra, sizeof(*extra)) == sizeof(*extra) &&
         file.write((const uint8_t *)data, dataSize) == dataSize;
    file.close();
  }
  Serial.printf("Brew history: %s slot %c (%ld samples)\n", ok ? "saved to" : "could not write", slot, count);
  if(ok) refreshSlotInfo();
  return ok ? BREW_SLOT_SAVED : BREW_SLOT_FS_ERROR;
}

// Clamped adjustment values.
static int16_t clampOffsetDeci(float offset){
  if(isnan(offset)) return 0;
  long deci = lroundf(offset * 10);
  if(deci > ADJUST_OFFSET_MAX_DECI) deci = ADJUST_OFFSET_MAX_DECI;
  if(deci < -ADJUST_OFFSET_MAX_DECI) deci = -ADJUST_OFFSET_MAX_DECI;
  return (int16_t)deci;
}

static uint8_t clampHeaterPower(int power){
  if(power <= 0) return 0;
  if(power < ADJUST_POWER_MIN) return ADJUST_POWER_MIN;
  return power > 100 ? 100 : power;
}

BrewSlotResult brewHistoryImportSlot(char slot, int mode, int power, float preheatDelta, const char *name,
                                     float offset, int heaterPower, const char *text){
  slot = toupper((unsigned char)slot);
  if(slot < BREW_SLOT_FIRST || slot > BREW_SLOT_LAST) return BREW_SLOT_INVALID;
  if(getMokaStatus() != 0) return BREW_SLOT_NOT_OFF;
  if((mode != STATUS_BREWING && mode != STATUS_MANUAL_POWER) || power < 0 || power > 100) return BREW_SLOT_BAD_DATA;

  BrewSample *data = (BrewSample *)malloc(BREW_HISTORY_CAPACITY * sizeof(BrewSample));
  if(!data) return BREW_SLOT_FS_ERROR;
  // One sample per line: seconds tempDeci pressureMbar targetDeci [duty
  // gainTenths [targetOverMbar]] (files exported before duty and gain had 4
  // values, before the over-pressure 6).
  long count = 0;
  bool valid = true;
  const char *p = text;
  while(valid && *p){
    const char *lineEnd = strchr(p, '\n');
    if(!lineEnd) lineEnd = p + strlen(p);
    long v[7] = { 0, 0, 0, 0, DUTY_UNKNOWN, 0, INT16_MIN };
    int n = 0;
    const char *q = p;
    while(n < 7){
      char *end;
      long value = strtol(q, &end, 10);
      if(end == q || end > lineEnd) break;
      v[n++] = value;
      q = end;
    }
    bool blank = true;
    for(const char *c = p; c < lineEnd; c++) if(!isspace((unsigned char)*c)) blank = false;
    p = *lineEnd ? lineEnd + 1 : lineEnd;
    if(blank) continue;
    valid = (n == 4 || n == 6 || n == 7) && count < BREW_HISTORY_CAPACITY &&
            v[0] >= 0 && v[0] <= UINT16_MAX &&
            (count == 0 || v[0] >= data[count - 1].seconds) &&
            v[1] >= INT16_MIN && v[1] <= INT16_MAX &&
            v[2] >= 0 && v[2] <= UINT16_MAX &&
            v[3] >= INT16_MIN && v[3] <= INT16_MAX &&
            v[4] >= 0 && v[4] <= 255 && v[5] >= 0 && v[5] <= 255 &&
            v[6] >= INT16_MIN && v[6] <= INT16_MAX;
    if(!valid) break;
    // Brews exported before the over-pressure was saved: from their target
    // at today's ambient pressure.
    int16_t over = n == 7 ? (int16_t)v[6] : targetOverPressure((int16_t)v[3]);
    data[count++] = { (uint16_t)v[0], (int16_t)v[1], (uint16_t)v[2], (int16_t)v[3],
                      (uint8_t)v[4], (uint8_t)v[5], over };
  }
  // An extraction is replayed from its targets: the first one must exist.
  if(valid && (count == 0 || (mode == STATUS_BREWING && data[0].targetDeci == INT16_MIN))) valid = false;
  // The preheat below the boiling point: as exported, or (older files) from
  // the first temperature against today's boiling point.
  int16_t preheatDeltaDeci = INT16_MIN;
  if(valid){
    if(!isnan(preheatDelta) && fabsf(preheatDelta) < 100) preheatDeltaDeci = (int16_t)lroundf(preheatDelta * 10);
    else if(data[0].tempDeci != INT16_MIN){
      double boiling = boilingPointNow();
      if(!isnan(boiling)) preheatDeltaDeci = (int16_t)(lround(boiling * 10) - data[0].tempDeci);
    }
  }
  SlotExtra extra = { preheatDeltaDeci, clampOffsetDeci(offset), clampHeaterPower(heaterPower), { 0, 0, 0 }, "" };
  cleanName(name, extra.name);
  BrewSlotResult result = valid ? writeSlotFile(slot, mode, (uint8_t)power, &extra, data, count)
                                : BREW_SLOT_BAD_DATA;
  free(data);
  return result;
}

BrewSlotResult brewHistoryDeleteSlot(char slot){
  slot = toupper((unsigned char)slot);
  if(slot < BREW_SLOT_FIRST || slot > BREW_SLOT_LAST) return BREW_SLOT_INVALID;
  if(!ensureSlotsFs()) return BREW_SLOT_FS_ERROR;
  char path[16];
  slotPath(slot, path, sizeof(path));
  bool ok = !SPIFFS.exists(path) || SPIFFS.remove(path);
  Serial.printf("Brew history: %s slot %c\n", ok ? "deleted" : "could not delete", slot);
  // The profile page reads the cached info: update it right away.
  refreshSlotInfo();
  return ok ? BREW_SLOT_SAVED : BREW_SLOT_FS_ERROR;
}

// Where the samples of a slot file start and how they are stored.
typedef struct {
  size_t sampleSize;        // older files have shorter samples
  size_t dataOffset;        // first sample
  SlotExtra extra;          // older files: preheat unknown, no adjustment, no name
} SlotLayout;

// Reads the header (and extra) of an open slot file. Leaves the file at the
// first sample.
static bool readHeader(File &file, SlotHeader *header, SlotLayout *layout){
  if(file.read((uint8_t *)header, sizeof(*header)) != sizeof(*header) || header->count == 0) return false;
  layout->dataOffset = sizeof(*header);
  layout->extra = { INT16_MIN, 0, 0, { 0, 0, 0 }, "" };
  if(header->magic == BREW_SLOT_MAGIC){
    SlotExtra extra;
    if(file.read((uint8_t *)&extra, sizeof(extra)) != sizeof(extra)) return false;
    layout->sampleSize = sizeof(BrewSample);
    layout->dataOffset += sizeof(extra);
    layout->extra = extra;
    cleanName(extra.name, layout->extra.name);
    layout->extra.offsetDeci = clampOffsetDeci(extra.offsetDeci / 10.0f);
    layout->extra.heaterPower = clampHeaterPower(extra.heaterPower);
  }
  else if(header->magic == BREW_SLOT_MAGIC_V3){
    SlotExtraV3 extra;
    if(file.read((uint8_t *)&extra, sizeof(extra)) != sizeof(extra)) return false;
    layout->sampleSize = sizeof(BrewSample);
    layout->dataOffset += sizeof(extra);
    layout->extra.preheatDeltaDeci = extra.preheatDeltaDeci;
    cleanName(extra.name, layout->extra.name);
  }
  else if(header->magic == BREW_SLOT_MAGIC_V2) layout->sampleSize = SAMPLE_V2_SIZE;
  else if(header->magic == BREW_SLOT_MAGIC_V1) layout->sampleSize = SAMPLE_V1_SIZE;
  else return false;
  return true;
}

// Reads one sample; older ones get duty/gain/over-pressure "unknown".
static bool readSample(File &file, const SlotLayout &layout, BrewSample *sample){
  sample->duty = DUTY_UNKNOWN;
  sample->gainTenths = 0;
  sample->targetOverMbar = INT16_MIN;
  return file.read((uint8_t *)sample, layout.sampleSize) == layout.sampleSize;
}

// Rewrites a slot with a new name (name != NULL) and/or adjustment (adjust).
static BrewSlotResult rewriteSlot(char slot, const char *name, bool adjust, int16_t offsetDeci, uint8_t heaterPower){
  slot = toupper((unsigned char)slot);
  if(slot < BREW_SLOT_FIRST || slot > BREW_SLOT_LAST) return BREW_SLOT_INVALID;
  if(!ensureSlotsFs()) return BREW_SLOT_FS_ERROR;
  char path[16];
  slotPath(slot, path, sizeof(path));
  if(!SPIFFS.exists(path)) return BREW_SLOT_EMPTY;
  File file = SPIFFS.open(path, FILE_READ);
  if(!file) return BREW_SLOT_FS_ERROR;
  SlotHeader header;
  SlotLayout layout;
  BrewSample *data = NULL;
  bool ok = readHeader(file, &header, &layout);
  if(ok){
    data = (BrewSample *)malloc(header.count * sizeof(BrewSample));
    ok = data != NULL;
    for(uint16_t k = 0; ok && k < header.count; k++) ok = readSample(file, layout, &data[k]);
  }
  file.close();
  BrewSlotResult result = BREW_SLOT_FS_ERROR;
  if(ok){
    // Rewritten in the current format: an older brew gets its over-pressures
    // and preheat from today's ambient pressure, as an import does.
    SlotExtra extra = layout.extra;
    if(header.magic != BREW_SLOT_MAGIC && header.magic != BREW_SLOT_MAGIC_V3){
      for(uint16_t k = 0; k < header.count; k++) data[k].targetOverMbar = targetOverPressure(data[k].targetDeci);
      double boiling = boilingPointNow();
      if(!isnan(boiling) && data[0].tempDeci != INT16_MIN) extra.preheatDeltaDeci = (int16_t)(lround(boiling * 10) - data[0].tempDeci);
    }
    if(name) cleanName(name, extra.name);
    if(adjust){
      extra.offsetDeci = offsetDeci;
      extra.heaterPower = heaterPower;
    }
    result = writeSlotFile(slot, header.mode, header.power, &extra, data, header.count);
  }
  free(data);
  return result;
}

BrewSlotResult brewHistoryRenameSlot(char slot, const char *name){
  return rewriteSlot(slot, name ? name : "", false, 0, 0);
}

BrewSlotResult brewHistoryAdjustSlot(char slot, float offset, int heaterPower){
  BrewSlotResult result = rewriteSlot(slot, NULL, true, clampOffsetDeci(offset), clampHeaterPower(heaterPower));
  // A saved adjustment replaces a pending "this brew only" one.
  if(result == BREW_SLOT_SAVED && onceSlot == toupper((unsigned char)slot) - BREW_SLOT_FIRST) onceSlot = -1;
  return result;
}

// Reads a slot file's header and duration; false when empty or invalid.
// samplesOut and nameOut (BREW_NAME_SIZE) are optional.
static bool readSlotHeader(char slot, SlotInfo *info, uint16_t *samplesOut, char *nameOut){
  char path[16];
  slotPath(slot, path, sizeof(path));
  if(!ensureSlotsFs() || !SPIFFS.exists(path)) return false;
  bool found = false;
  File file = SPIFFS.open(path, FILE_READ);
  SlotHeader header;
  SlotLayout layout;
  if(file && readHeader(file, &header, &layout)){
    // Preheat temperature = temperature when the brew started (first
    // sample); duration = time of the last sample.
    BrewSample first, last;
    bool ok = readSample(file, layout, &first);
    file.seek(layout.dataOffset + (header.count - 1) * layout.sampleSize);
    if(ok && readSample(file, layout, &last)){
      info->present = true;
      info->seconds = last.seconds;
      info->mode = header.mode;
      info->power = header.power;
      info->preheatDeci = first.tempDeci;
      info->preheatDeltaDeci = layout.extra.preheatDeltaDeci;
      info->offsetDeci = layout.extra.offsetDeci;
      info->heaterPower = layout.extra.heaterPower;
      if(samplesOut) *samplesOut = header.count;
      if(nameOut) memcpy(nameOut, layout.extra.name, BREW_NAME_SIZE);
      found = true;
    }
  }
  if(file) file.close();
  return found;
}

static bool readSlotInfo(char slot, SlotInfo *info, char *nameOut){
  return readSlotHeader(slot, info, NULL, nameOut);
}

// The highest extraction target of a slot and its curve for the screen
// (reads all its samples).
static void scanSlot(char slot, SlotInfo *info){
  int index = slot - BREW_SLOT_FIRST;
  int16_t overs[BREW_CURVE_POINTS], targets[BREW_CURVE_POINTS];
  for(int k = 0; k < BREW_CURVE_POINTS; k++){
    overs[k] = targets[k] = curveTemp[index][k] = INT16_MIN;
  }
  info->curveOver = false;
  char path[16];
  slotPath(slot, path, sizeof(path));
  File file = SPIFFS.open(path, FILE_READ);
  if(!file) return;
  SlotHeader header;
  SlotLayout layout;
  if(readHeader(file, &header, &layout)){
    BrewSample sample;
    bool allOver = true;
    int duration = info->seconds > 0 ? info->seconds : 1;
    for(uint16_t k = 0; k < header.count && readSample(file, layout, &sample); k++){
      int point = (int)(((long)sample.seconds * (BREW_CURVE_POINTS - 1) + duration / 2) / duration);
      if(point >= BREW_CURVE_POINTS) point = BREW_CURVE_POINTS - 1;
      curveTemp[index][point] = sample.tempDeci;
      if(sample.targetDeci == INT16_MIN) continue;
      targets[point] = sample.targetDeci;
      overs[point] = sample.targetOverMbar;
      if(sample.targetOverMbar == INT16_MIN) allOver = false;
      else if(info->peakOverMbar == INT16_MIN || sample.targetOverMbar > info->peakOverMbar) info->peakOverMbar = sample.targetOverMbar;
      if(info->peakTargetDeci == INT16_MIN || sample.targetDeci > info->peakTargetDeci) info->peakTargetDeci = sample.targetDeci;
    }
    // Replayed from the temperatures (see loadSlotTargets): so is the peak.
    if(!allOver) info->peakOverMbar = INT16_MIN;
    info->curveOver = allOver;
    memcpy(curveTarget[index], allOver ? overs : targets, sizeof(overs));
  }
  file.close();
}

static void refreshSlotInfo(){
  for(char slot = BREW_SLOT_FIRST; slot <= BREW_SLOT_LAST; slot++){
    SlotInfo info = { false, 0, 0, 0, INT16_MIN, INT16_MIN, INT16_MIN, INT16_MIN, 0, 0, false };
    char name[BREW_NAME_SIZE] = "";
    if(readSlotInfo(slot, &info, name)) scanSlot(slot, &info);
    int index = slot - BREW_SLOT_FIRST;
    slotInfo[index].peakOverMbar = info.peakOverMbar;
    slotInfo[index].peakTargetDeci = info.peakTargetDeci;
    slotInfo[index].offsetDeci = info.offsetDeci;
    slotInfo[index].heaterPower = info.heaterPower;
    slotInfo[index].curveOver = info.curveOver;
    memcpy(slotNames[index], name, BREW_NAME_SIZE);
    slotInfo[index].seconds = info.seconds;
    slotInfo[index].mode = info.mode;
    slotInfo[index].power = info.power;
    slotInfo[index].preheatDeci = info.preheatDeci;
    slotInfo[index].preheatDeltaDeci = info.preheatDeltaDeci;
    slotInfo[index].present = info.present;
  }
}

static bool validSlotIndex(int index){
  return index >= 0 && index <= BREW_SLOT_LAST - BREW_SLOT_FIRST;
}

bool brewSlotPresent(int index){
  return validSlotIndex(index) && slotInfo[index].present;
}

int brewSlotSeconds(int index){
  return validSlotIndex(index) ? slotInfo[index].seconds : 0;
}

// Adjustment the next replay of a slot uses: "this brew only" when set for
// it, otherwise the one saved with the profile.
float brewSlotOffset(int index){
  if(!brewSlotPresent(index)) return 0;
  return (onceSlot == index ? onceOffsetDeci : slotInfo[index].offsetDeci) / 10.0f;
}

int brewSlotHeaterPower(int index){
  if(!brewSlotPresent(index)) return 0;
  return onceSlot == index ? onceHeaterPower : slotInfo[index].heaterPower;
}

bool brewSlotAdjustOnce(int index){
  return onceSlot >= 0 && onceSlot == index;
}

float brewSlotSavedOffset(int index){
  return brewSlotPresent(index) ? slotInfo[index].offsetDeci / 10.0f : 0;
}

int brewSlotSavedHeaterPower(int index){
  return brewSlotPresent(index) ? slotInfo[index].heaterPower : 0;
}

void brewProfileAdjustOnce(int index, float offset, int heaterPower){
  if(!brewSlotPresent(index)) return;
  onceOffsetDeci = clampOffsetDeci(offset);
  onceHeaterPower = clampHeaterPower(heaterPower);
  onceSlot = index;
}

void brewProfileClearOnce(void){
  onceSlot = -1;
}

float brewSlotPeakTarget(int index){
  if(!brewSlotPresent(index)) return NAN;
  float offset = brewSlotOffset(index);
  if(slotInfo[index].peakOverMbar != INT16_MIN) return profileTarget(slotInfo[index].peakOverMbar, true) + offset;
  if(slotInfo[index].peakTargetDeci != INT16_MIN) return slotInfo[index].peakTargetDeci / 10.0 + offset;
  return NAN;
}

int brewSlotCurve(int index, float *targets, float *temps){
  if(!brewSlotPresent(index)) return 0;
  float offset = brewSlotOffset(index);
  int16_t lastTarget = INT16_MIN, lastTemp = INT16_MIN;
  for(int k = 0; k < BREW_CURVE_POINTS; k++){
    // Gaps (fewer samples than points) take the previous value.
    if(curveTarget[index][k] != INT16_MIN) lastTarget = curveTarget[index][k];
    if(curveTemp[index][k] != INT16_MIN) lastTemp = curveTemp[index][k];
    targets[k] = lastTarget == INT16_MIN ? NAN : profileTarget(lastTarget, slotInfo[index].curveOver) + offset;
    temps[k] = lastTemp == INT16_MIN ? NAN : lastTemp / 10.0f;
  }
  return BREW_CURVE_POINTS;
}

int brewSlotPower(int index){
  return brewSlotPresent(index) ? slotInfo[index].power : 0;
}

bool brewHistoryLastBrew(int *mode, int *seconds, float *peakTarget, bool *fromProfile){
  if(historyMutex == NULL) return false;
  xSemaphoreTake(historyMutex, portMAX_DELAY);
  bool found = totalSamples > 0 && sessionMode != 0 && !sessionActive;
  if(found){
    long oldest = totalSamples > BREW_HISTORY_CAPACITY ? totalSamples - BREW_HISTORY_CAPACITY : 0;
    int16_t peak = INT16_MIN;
    for(long i = oldest; i < totalSamples; i++){
      int16_t target = samples[i % BREW_HISTORY_CAPACITY].targetDeci;
      if(target != INT16_MIN && (peak == INT16_MIN || target > peak)) peak = target;
    }
    *mode = sessionMode;
    *seconds = samples[(totalSamples - 1) % BREW_HISTORY_CAPACITY].seconds;
    *peakTarget = peak == INT16_MIN ? NAN : peak / 10.0;
    *fromProfile = sessionProfile >= 0;
  }
  xSemaphoreGive(historyMutex);
  return found;
}

const char *brewSlotName(int index){
  return validSlotIndex(index) && slotInfo[index].present ? slotNames[index] : "";
}

int brewSlotMode(int index){
  return validSlotIndex(index) ? slotInfo[index].mode : 0;
}

float brewSlotPreheat(int index){
  if(!brewSlotPresent(index)) return NAN;
  // Whole degrees, as the preheat target it is applied as. Saved below the
  // boiling point: today's boiling point minus that; older files: the
  // temperature it started at.
  float offset = brewSlotOffset(index);
  if(slotInfo[index].preheatDeltaDeci != INT16_MIN){
    double boiling = boilingPointNow();
    if(!isnan(boiling)) return floorf(boiling - slotInfo[index].preheatDeltaDeci / 10.0 + offset);
  }
  if(slotInfo[index].preheatDeci == INT16_MIN) return NAN;
  return floorf(slotInfo[index].preheatDeci / 10.0 + offset);
}

// Once a profile's preheat temperature is reached, the button stays EXTRACT
// until the temperature drops this far below it: the PID hovers around the
// target, which made the button flip between PREHEAT and EXTRACT.
#define PROFILE_PREHEAT_HYSTERESIS 1.0
static volatile int preheatReachedProfile = -1;   // slot index, -1 = none

bool brewProfileNeedsPreheat(int index){
  int status = getMokaStatus();
  if(status != 0 && status != 1) return false;
  float preheat = brewSlotPreheat(index);
  if(isnan(preheat)) return false;
  // Preheat cannot go above its limit: EXTRACT once that is reached.
  if(preheat > getHeatingLimit()) preheat = getHeatingLimit();
  float temp = getCurrentTemp();
  if(isnan(temp) || temp <= -127.0){
    preheatReachedProfile = -1;
    return true;
  }
  if(preheatReachedProfile == index){
    if(temp >= preheat - PROFILE_PREHEAT_HYSTERESIS) return false;
    preheatReachedProfile = -1;
    return true;
  }
  if(temp >= preheat){
    preheatReachedProfile = index;
    return false;
  }
  return true;
}

// Reads every second of an extraction slot into a new array of seconds + 1
// values (gaps filled with the previous one): the target over-pressures
// (*overPressure true) when the file has them for every target, otherwise
// the absolute targets.
static int16_t *loadSlotTargets(char slot, int seconds, bool *overPressure){
  char path[16];
  slotPath(slot, path, sizeof(path));
  if(!ensureSlotsFs()) return NULL;
  File file = SPIFFS.open(path, FILE_READ);
  if(!file) return NULL;
  int16_t *targets = NULL;
  SlotHeader header;
  SlotLayout layout;
  if(readHeader(file, &header, &layout)){
    targets = (int16_t *)malloc((seconds + 1) * sizeof(int16_t));
    int16_t *absolute = (int16_t *)malloc((seconds + 1) * sizeof(int16_t));
    if(targets && absolute){
      bool allOver = true;
      for(int s = 0; s <= seconds; s++) targets[s] = absolute[s] = INT16_MIN;
      BrewSample sample;
      for(uint16_t k = 0; k < header.count; k++){
        if(!readSample(file, layout, &sample)) break;
        if(sample.seconds > seconds) continue;
        absolute[sample.seconds] = sample.targetDeci;
        targets[sample.seconds] = sample.targetOverMbar;
        if(sample.targetDeci != INT16_MIN && sample.targetOverMbar == INT16_MIN) allOver = false;
      }
      *overPressure = allOver;
      if(!allOver) memcpy(targets, absolute, (seconds + 1) * sizeof(int16_t));
      int16_t last = INT16_MIN;
      for(int s = 0; s <= seconds; s++){
        if(targets[s] == INT16_MIN) targets[s] = last;
        else last = targets[s];
      }
      // No target at all (or none before the first gap): nothing to follow.
      if(targets[0] == INT16_MIN){
        free(targets);
        targets = NULL;
      }
    }
    else{
      free(targets);
      targets = NULL;
    }
    free(absolute);
  }
  file.close();
  return targets;
}

bool brewProfileStart(int index){
  if(!brewSlotPresent(index) || historyMutex == NULL) return false;
  int mode = slotInfo[index].mode;
  int seconds = slotInfo[index].seconds;
  int16_t *targets = NULL;
  bool overPressure = false;
  if(mode == STATUS_BREWING){
    targets = loadSlotTargets(BREW_SLOT_FIRST + index, seconds, &overPressure);
    if(!targets) return false;
  }
  else if(mode != STATUS_MANUAL_POWER){
    return false;
  }

  xSemaphoreTake(historyMutex, portMAX_DELAY);
  stopPlayback();
  playMode = mode;
  playSeconds = seconds;
  playTargets = targets;
  playOverPressure = overPressure;
  playOffset = brewSlotOffset(index);
  int heaterPower = brewSlotHeaterPower(index);
  playStartMs = millis();
  playSlot = index;
  playing = true;
  if(mode == STATUS_BREWING){
    // Profiles saved before the heater power was recorded: the setting's.
    // The adjusted heater power, or the one it was brewed with (profiles saved
    // before the heater power was recorded: the setting's).
    profileBrewOn(profileTarget(targets[0], overPressure) + playOffset,
                  heaterPower > 0 ? heaterPower : slotInfo[index].power);
  }
  else{
    // Slots saved before the percentage was recorded: the last one used.
    int power = slotInfo[index].power;
    manualPowerOn(power > 0 ? power : getManualPower());
  }
  // Refused (no valid temperature reading).
  bool started = getMokaStatus() == mode;
  if(!started) stopPlayback();
  // "This brew only" is used up by this replay.
  else if(onceSlot == index) onceSlot = -1;
  xSemaphoreGive(historyMutex);
  Serial.printf("Profile %c: %s\n", BREW_SLOT_FIRST + index, started ? "started" : "could not start");
  return started;
}

int brewHistoryCurve(float *targets, float *temps){
  if(historyMutex == NULL) return 0;
  for(int k = 0; k < BREW_CURVE_POINTS; k++) targets[k] = temps[k] = NAN;
  xSemaphoreTake(historyMutex, portMAX_DELAY);
  long oldest = totalSamples > BREW_HISTORY_CAPACITY ? totalSamples - BREW_HISTORY_CAPACITY : 0;
  int count = 0;
  if(totalSamples > oldest){
    int duration = samples[(totalSamples - 1) % BREW_HISTORY_CAPACITY].seconds;
    if(duration < 1) duration = 1;
    for(long i = oldest; i < totalSamples; i++){
      const BrewSample &sample = samples[i % BREW_HISTORY_CAPACITY];
      int point = sample.seconds * (BREW_CURVE_POINTS - 1) / duration;
      if(point >= BREW_CURVE_POINTS) point = BREW_CURVE_POINTS - 1;
      if(sample.tempDeci != INT16_MIN) temps[point] = sample.tempDeci / 10.0f;
      if(sample.targetDeci != INT16_MIN) targets[point] = sample.targetDeci / 10.0f;
    }
    count = BREW_CURVE_POINTS;
  }
  xSemaphoreGive(historyMutex);
  return count;
}

int brewHistoryRunSeconds(void){
  if(historyMutex == NULL) return -1;
  xSemaphoreTake(historyMutex, portMAX_DELAY);
  int seconds = sessionActive ? (int)((millis() - sessionStartMs) / 1000) : -1;
  xSemaphoreGive(historyMutex);
  return seconds;
}

int brewProfileElapsed(void){
  if(historyMutex == NULL) return -1;
  xSemaphoreTake(historyMutex, portMAX_DELAY);
  int elapsed = playing ? (int)((millis() - playStartMs) / 1000) : -1;
  xSemaphoreGive(historyMutex);
  return elapsed;
}

String brewSlotsJson(){
  String json = "{";
  for(char slot = BREW_SLOT_FIRST; slot <= BREW_SLOT_LAST; slot++){
    if(slot != BREW_SLOT_FIRST) json += ',';
    json += '"';
    json += slot;
    json += "\":";

    SlotInfo info = { false, 0, 0, 0, INT16_MIN, INT16_MIN, INT16_MIN, INT16_MIN, 0, 0, false };
    uint16_t sampleCount = 0;
    char name[BREW_NAME_SIZE] = "";
    if(readSlotHeader(slot, &info, &sampleCount, name)){
      json += "{\"name\":";
      appendJsonString(json, name);
      json += ",\"offset\":";
      json += String(info.offsetDeci / 10.0, 1);
      json += ",\"heaterPower\":";
      json += info.heaterPower;
      json += ",\"samples\":";
      json += sampleCount;
      json += ",\"seconds\":";
      json += info.seconds;
      json += ",\"mode\":";
      json += info.mode;
      json += '}';
    }
    else{
      json += "null";
    }
  }
  json += '}';
  return json;
}

// [seconds,tempC|null,pressureBar|null,targetC|null,duty%|null,gainRatio|null,
//  targetOverBar|null]
static void appendSampleJson(String &json, const BrewSample &s){
  json += '[';
  json += s.seconds;
  json += ',';
  if(s.tempDeci == INT16_MIN) json += "null";
  else json += String(s.tempDeci / 10.0, 1);
  json += ',';
  if(s.pressureMbar == 0) json += "null";
  else json += String(s.pressureMbar / 1000.0, 3);
  json += ',';
  if(s.targetDeci == INT16_MIN) json += "null";
  else json += String(s.targetDeci / 10.0, 1);
  json += ',';
  if(s.duty == DUTY_UNKNOWN) json += "null";
  else json += s.duty;
  json += ',';
  if(s.gainTenths == 0) json += "null";
  else json += String(s.gainTenths / 10.0, 1);
  json += ',';
  if(s.targetOverMbar == INT16_MIN) json += "null";
  else json += String(s.targetOverMbar / 1000.0, 3);
  json += ']';
}

String brewSlotJson(char slot){
  slot = toupper((unsigned char)slot);
  if(slot < BREW_SLOT_FIRST || slot > BREW_SLOT_LAST) return "";
  char path[16];
  slotPath(slot, path, sizeof(path));
  if(!ensureSlotsFs() || !SPIFFS.exists(path)) return "";
  File file = SPIFFS.open(path, FILE_READ);
  if(!file) return "";
  String json;
  SlotHeader header;
  SlotLayout layout;
  if(readHeader(file, &header, &layout)){
    json.reserve(64 + header.count * 34);
    json += "{\"slot\":\"";
    json += slot;
    json += "\",\"mode\":";
    json += header.mode;
    json += ",\"power\":";
    json += header.power;
    json += ",\"name\":";
    appendJsonString(json, layout.extra.name);
    json += ",\"offset\":";
    json += String(layout.extra.offsetDeci / 10.0, 1);
    json += ",\"heaterPower\":";
    json += layout.extra.heaterPower;
    json += ",\"preheatDelta\":";
    if(layout.extra.preheatDeltaDeci == INT16_MIN) json += "null";
    else json += String(layout.extra.preheatDeltaDeci / 10.0, 1);
    json += ",\"samples\":[";
    BrewSample sample;
    for(uint16_t k = 0; k < header.count; k++){
      if(!readSample(file, layout, &sample)) break;
      if(k > 0) json += ',';
      appendSampleJson(json, sample);
    }
    json += "]}";
  }
  file.close();
  return json;
}

String brewHistoryJson(long session, long from){
  if(historyMutex == NULL) return "{\"session\":0,\"mode\":0,\"active\":false,\"next\":0,\"samples\":[]}";
  xSemaphoreTake(historyMutex, portMAX_DELAY);

  long oldest = totalSamples > BREW_HISTORY_CAPACITY ? totalSamples - BREW_HISTORY_CAPACITY : 0;
  // Another session (or a page loading for the first time): send everything.
  if(session != sessionId || from < oldest || from > totalSamples) from = oldest;

  String json;
  json.reserve(64 + (totalSamples - from) * 34);
  json += "{\"session\":";
  json += sessionId;
  json += ",\"mode\":";
  json += sessionMode;
  json += ",\"active\":";
  json += sessionActive ? "true" : "false";
  json += ",\"status\":";
  json += getMokaStatus();
  json += ",\"profile\":";
  if(sessionProfile < 0) json += "null";
  else{
    json += '"';
    json += (char)(BREW_SLOT_FIRST + sessionProfile);
    json += '"';
  }
  json += ",\"next\":";
  json += totalSamples;
  json += ",\"samples\":[";
  for(long i = from; i < totalSamples; i++){
    const BrewSample &s = samples[i % BREW_HISTORY_CAPACITY];
    if(i > from) json += ',';
    appendSampleJson(json, s);
  }
  json += "]}";

  xSemaphoreGive(historyMutex);
  return json;
}

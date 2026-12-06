#pragma once

// Brew history: one sample per second of the current (or last) extraction
// (status 2) or manual power run (status 3), kept on the device so the brew
// page can load the whole curve at once and then fetch only new samples.
// The last brew stays available until the next one starts, which clears it.

#include <stdbool.h>

// Brew names: up to BREW_NAME_SIZE - 1 bytes of UTF-8.
#define BREW_NAME_SIZE 24
// Points of a saved brew's curve for the screen (brewSlotCurve).
#define BREW_CURVE_POINTS 64

#ifdef __cplusplus
extern "C" {
#endif

// Mounts the saved brews' filesystem (formatting it on a new board) and
// starts the recording task. Call once from setup(): formatting needs its
// large stack.
void brewHistoryStart(void);

// Pressure inside the moka (bar), estimated from the temperature once it is
// above the boiling point; the ambient pressure below it.
float brewInternalPressure(void);

// Saved slots, index 0..2 = 'A'..'C'. Cached in memory (read at startup and
// after each save), so the UI never touches the filesystem.
bool brewSlotPresent(int index);
int brewSlotSeconds(int index);   // duration of the saved brew
int brewSlotMode(int index);      // 2 extraction, 3 manual power
// Name given to a saved brew, "" when none (or the slot is empty).
const char *brewSlotName(int index);
// Highest extraction target of a saved brew (C), as it would be replayed
// today (see brewProfileStart); NAN for manual power or when unknown.
float brewSlotPeakTarget(int index);
// Manual power percentage of a saved manual power run (0 = not recorded).
int brewSlotPower(int index);
// The saved brew's curve as it would be replayed today, BREW_CURVE_POINTS
// points over its duration: targets (C, adjustment included; NAN for manual
// power) and the temperatures it was brewed with (C, NAN = none). Returns
// the number of points, 0 when the slot is empty.
int brewSlotCurve(int index, float *targets, float *temps);

// ---- Profile adjustments ----
// Every target and the preheat of a replay shifted by an offset (C, +-5),
// and its heater power (%, 50-100; 0 = as it was brewed). Saved with the
// profile (brewHistoryAdjustSlot, every replay) or for the next replay only.
// What the next replay of a slot uses:
float brewSlotOffset(int index);
int brewSlotHeaterPower(int index);
bool brewSlotAdjustOnce(int index);   // true: "this brew only"
// Saved with the profile:
float brewSlotSavedOffset(int index);
int brewSlotSavedHeaterPower(int index);
// For the next replay of that slot only (replaces a previous one).
void brewProfileAdjustOnce(int index, float offset, int heaterPower);
void brewProfileClearOnce(void);
// The last recorded brew, once it has finished: mode (2 extraction, 3 manual
// power), duration (s), highest target (C, NAN for manual power), and
// whether it replayed a saved brew. False when none (or still running).
bool brewHistoryLastBrew(int *mode, int *seconds, float *peakTarget, bool *fromProfile);
// Preheat temperature (C, whole degrees) of a saved brew: today's boiling
// point minus how far below it the brew started (saved with it); brews saved
// before that: the temperature it started at (first sample). NAN when
// unknown.
float brewSlotPreheat(int index);

// ---- Profile playback (EXTRACT on the profile page) ----
// True while OFF or preheating below the profile's preheat temperature: the
// button preheats first and becomes EXTRACT once it is reached, staying so
// until the temperature drops 1 C below it.
bool brewProfileNeedsPreheat(int index);
// Replays a saved brew: an extraction follows its saved targets second by
// second, each as the temperature that gives the same pressure over the
// ambient pressure as when it was brewed (older brews: the same temperature);
// manual power runs at its saved percentage; both switch off at the saved
// duration. False when the slot is empty/unreadable or the moka refused
// to start (no valid temperature reading).
bool brewProfileStart(int index);
// Seconds since the running profile started, -1 when none is running.
int brewProfileElapsed(void);
// Seconds since the running extraction or manual power run started, -1 when
// none is running.
int brewHistoryRunSeconds(void);
// The current (or last) brew as BREW_CURVE_POINTS points over its duration:
// targets and temperatures (C, NAN = none). 0 when nothing was recorded.
int brewHistoryCurve(float *targets, float *temps);

// ---- Saved brews: slots A, B and C (files in the SPIFFS partition) ----
// Result of brewHistorySaveSlot().
typedef enum {
  BREW_SLOT_SAVED = 0,
  BREW_SLOT_INVALID,     // slot is not A, B or C
  BREW_SLOT_NOT_OFF,     // the moka is not OFF (status 0)
  BREW_SLOT_EMPTY,       // no finished brew recorded
  BREW_SLOT_FS_ERROR,    // filesystem / memory error
  BREW_SLOT_BAD_DATA     // imported brew is not valid
} BrewSlotResult;
// Saves the last recorded brew into slot 'A', 'B' or 'C' (overwriting it),
// with a name (NULL or "" = none). Only allowed while the moka is OFF, i.e.
// the brew has finished.
BrewSlotResult brewHistorySaveSlot(char slot, const char *name);
// Names (or renames, "" = no name) the brew saved in slot 'A', 'B' or 'C'.
// BREW_SLOT_EMPTY when the slot holds none.
BrewSlotResult brewHistoryRenameSlot(char slot, const char *name);
// Saves an adjustment with the brew in slot 'A', 'B' or 'C' (offset C,
// heater power %; 0 / 0 = none).
BrewSlotResult brewHistoryAdjustSlot(char slot, float offset, int heaterPower);
// Writes an imported brew into slot 'A', 'B' or 'C' (overwriting it). mode is
// 2 or 3, power the manual power percentage (0 = not recorded),
// preheatDelta how far below the boiling point it started (C; NAN: from its
// first temperature and today's boiling point); text holds one sample per
// line, "seconds tempDeci pressureMbar targetDeci [duty gainTenths
// [targetOverMbar]]" (0.1 C, mbar, %, ratio x10, mbar; -32768 / 0 / 255 / 0 /
// -32768 for no value, as BrewSample; without targetOverMbar it is worked out
// from the target at today's ambient pressure). Only while the moka is OFF.
BrewSlotResult brewHistoryImportSlot(char slot, int mode, int power, float preheatDelta, const char *name,
                                     float offset, int heaterPower, const char *text);
// Deletes the brew saved in slot 'A', 'B' or 'C'. Returns BREW_SLOT_SAVED on
// success (also when the slot was already empty), BREW_SLOT_INVALID or
// BREW_SLOT_FS_ERROR otherwise.
BrewSlotResult brewHistoryDeleteSlot(char slot);

#ifdef __cplusplus
} // extern "C"

#include <Arduino.h>
// JSON for GET /brewHistory?session=S&from=N:
// {"session":S,"mode":2|3,"active":true|false,"status":N,
//  "profile":"A"|"B"|"C"|null (saved brew this session replays),"next":M,
//  "samples":[[seconds,tempC|null,pressureBar|null,targetC|null,duty%|null,gainRatio|null,
//              targetOverBar|null],...]}
// targetOverBar: the pressure the target produces over the ambient pressure
// (negative below the boiling point).
// Pressure and target are recorded for extractions only (null in manual
// power, which has no PID).
// Samples start at index N when S is the current session, otherwise at the
// oldest one kept (the client starts over).
String brewHistoryJson(long session, long from);

// {"A":{"name":"...","offset":C,"heaterPower":p,"samples":n,"seconds":s,"mode":2|3}|null,"B":...,"C":...}
String brewSlotsJson();
// Samples of the brew saved in slot 'A', 'B' or 'C', for GET /brewSlot:
// {"slot":"A","mode":2|3,"power":p,"name":"...","offset":C,"heaterPower":p,"preheatDelta":C|null,"samples":[...]}
// (offset / heaterPower: the adjustment saved with it, 0 = none).
// (same sample format as brewHistoryJson). "" when the slot is empty or
// unreadable.
String brewSlotJson(char slot);
#endif

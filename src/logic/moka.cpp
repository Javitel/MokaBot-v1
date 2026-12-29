#include <Arduino.h>
#include <Wire.h> 
//#include <Adafruit_ADS1X15.h>
#include "ADS1X15.h"
#include "devices/beep.hpp"
#include "esp_task_wdt.h"
#include <AutoPID.h>
#include "moka.hpp"
#include <Preferences.h>
#include "logic/prefsLock.hpp"
#include <time.h>
#include "logic/pressureSensor.hpp"
#include "devices/boardPins.hpp"
#include "taskCores.hpp"
#include "logic/brewLog.hpp"

const int RelayActivationValue = HIGH;
//const int pinDataDQ = 33;
const int pinHeater = PIN_HEATER;

// The heater output. Boards with a second heater pin (PIN_HEATER_2) switch
// both together, so either wiring works.
static void heaterWrite(int level){
  digitalWrite(pinHeater, level);
#ifdef PIN_HEATER_2
  digitalWrite(PIN_HEATER_2, level);
#endif
}
//const int pinNTC = 27;

boolean running = false;
boolean changePending = false;

//Adafruit_ADS1115 ads;
ADS1115 ads(0x48);

double gain=1.0;

double heat = 92.0;
double boil = 106.0;
double target =0.0;
double temperature;
double bloomDefaultTargetTime = 0;
double bloomCurrentTargetTime = 0;
double bloomOffset = 0;
// Manual power mode switches itself off this many degrees above the boiling
// point (may be negative). Saved in Preferences, set from the settings page.
int manualCutoffAboveBoiling = 3;
// Accepted range for manualCutoffAboveBoiling (C relative to boiling).
#define MANUAL_CUTOFF_MIN -10
#define MANUAL_CUTOFF_MAX 10

// Hard safety limit for every mode: above this temperature the heater is
// switched off and the moka goes OFF, whatever the target or cut-off is
// (a high target or a typo in the settings must not boil the pot dry or drive
// it to its safety valve). Above the highest target (MAX_BOILING_TARGET) and
// below the hardware thermostat, which cuts the heater at 140 C.
#define MAX_SAFE_TEMP 135.0
// Upper limits for the targets (set with +/- and loaded from settings).
#define MAX_HEATING_TARGET 110.0
#define MAX_BOILING_TARGET 125.0

// Preheat never goes above the boiling point (at the current pressure) plus
// this offset, so the water does not boil before extracting. Saved in
// Preferences, set from the settings page; only zero or negative.
double preheatOffset = -2;
#define PREHEAT_OFFSET_MIN -10.0
#define PREHEAT_OFFSET_MAX 0.0

// Extraction (normal or profile): once the target has been reached
// (targetReached: crossed from below since it was set), a temperature more than this above it for more than half
// of the last overshootSeconds means the boiler is running low on water (the
// temperature climbs while the PID has cut the heater) and the brew ends.
// Both saved in Preferences, set from the settings page.
// 0.5 C: recorded brews with the per-target PID preset overshot by at most
// 0.41 C, and the boiler running dry went past 106.5 C at a 106 C target.
double overshootMargin = 0.7;
#define OVERSHOOT_MARGIN_MIN 0.7
#define OVERSHOOT_MARGIN_MAX 10.0
// The default of earlier versions: a device that saved its settings holds it
// and follows the current default instead.
#define OVERSHOOT_MARGIN_OLD_DEFAULT 2.0
// Readings jump by a few tenths for a moment (one went over 106.5 C and came
// straight back), so a window: the seconds above the margin among the last
// overshootSeconds must be more than half. "In a row" missed a boiler running
// dry whose reading kept dipping just under the margin (above for 1-4 s at a
// time); a lone spike is 1 s of 10. 0 = at once.
double overshootSeconds = 10;
#define OVERSHOOT_SECONDS_MAX 60
// One flag per second (above the margin at any reading of that second).
static bool overshootSecondAbove[OVERSHOOT_SECONDS_MAX];
static uint32_t overshootSecond = 0;     // millis() / 1000 of the newest flag
static int overshootSecondsFilled = 0;   // flags recorded since the reset

static void overshootWindowReset(){
  overshootSecondsFilled = 0;
}

// Records whether the temperature is above the margin now; returns the
// seconds above among the last `window` (the current second included).
static int overshootWindowAdd(bool above, int window){
  uint32_t second = millis() / 1000;
  if(overshootSecondsFilled == 0 || second != overshootSecond){
    // New second(s); seconds without a reading count as not above.
    uint32_t gap = overshootSecondsFilled == 0 ? 1 : second - overshootSecond;
    if(gap > OVERSHOOT_SECONDS_MAX) gap = OVERSHOOT_SECONDS_MAX;
    for(uint32_t k = 1; k <= gap; k++){
      overshootSecondAbove[(overshootSecond + k) % OVERSHOOT_SECONDS_MAX] = false;
    }
    if(overshootSecondsFilled == 0) overshootSecondAbove[second % OVERSHOOT_SECONDS_MAX] = false;
    overshootSecond = second;
    overshootSecondsFilled += gap;
    if(overshootSecondsFilled > OVERSHOOT_SECONDS_MAX) overshootSecondsFilled = OVERSHOOT_SECONDS_MAX;
  }
  if(above) overshootSecondAbove[second % OVERSHOOT_SECONDS_MAX] = true;
  int count = 0;
  int span = window < overshootSecondsFilled ? window : overshootSecondsFilled;
  for(int k = 0; k < span; k++){
    if(overshootSecondAbove[(second + OVERSHOOT_SECONDS_MAX - k) % OVERSHOOT_SECONDS_MAX]) count++;
  }
  return count;
}

// ---- Temperature trend (speed and acceleration) ------------------------------
// A quadratic least-squares fit over the last TREND_SECONDS one-second means
// gives the temperature's speed (C/s, now) and acceleration (C/s^2). The
// overshoot stop uses them to tell a boiler running dry from a temperature
// that is above the margin but settling by itself:
//  - lowering the target cuts the heater well below what holds the
//    temperature, so the boiler cools (about -0.03 to -0.07 C/s);
//  - coasting past a target after a climb (the heater was driving harder a
//    moment ago) brakes hard: -0.008 to -0.019 C/s^2 in recorded brews.
// Running dry, the temperature holds or climbs with the heater below its
// holding power: in the recorded dry boilers (106 C target) the speed stayed
// above -0.013 C/s and the acceleration above -0.004 C/s^2.
#define TREND_SECONDS       20
#define TREND_MIN_SAMPLES   8       // fewer: no trend, the stop is not held
#define TREND_FALLING       -0.015  // C/s: below this the temperature is falling
#define TREND_DECELERATING  -0.006  // C/s^2: below this it is braking to a peak
// Overshoot only while the temperature still climbs faster than this: going
// too fast past the target (a boiler running dry), not resting above it.
#define OVERSHOOT_RISE       0.02   // C/s
#define TREND_MAX_GAP_S     3       // a longer gap between samples starts over

static float trendTemp[TREND_SECONDS];
static uint32_t trendSec[TREND_SECONDS];
static int trendCount = 0, trendHead = 0;     // samples, index of the next
static uint32_t trendCurrentSec = 0;
static double trendSecSum = 0;
static int trendSecReadings = 0;

// Adds a reading; one sample (the mean) per second.
static void trendAdd(double temp){
  if(isnan(temp)) return;
  uint32_t second = millis() / 1000;
  if(trendSecReadings > 0 && second != trendCurrentSec){
    if(trendCount > 0 && trendCurrentSec - trendSec[(trendHead + TREND_SECONDS - 1) % TREND_SECONDS] > TREND_MAX_GAP_S){
      trendCount = 0;
    }
    trendTemp[trendHead] = trendSecSum / trendSecReadings;
    trendSec[trendHead] = trendCurrentSec;
    trendHead = (trendHead + 1) % TREND_SECONDS;
    if(trendCount < TREND_SECONDS) trendCount++;
    trendSecSum = 0;
    trendSecReadings = 0;
  }
  trendCurrentSec = second;
  trendSecSum += temp;
  trendSecReadings++;
}

// Fits T = c0 + c1 t + c2 t^2 (t in s, 0 = newest sample): speed c1 and
// acceleration 2 c2. False with too few or stale samples.
static bool trendFit(double *rate, double *accel){
  if(trendCount < TREND_MIN_SAMPLES) return false;
  uint32_t newest = trendSec[(trendHead + TREND_SECONDS - 1) % TREND_SECONDS];
  if(millis() / 1000 - newest > TREND_MAX_GAP_S) return false;
  double s[5] = { 0, 0, 0, 0, 0 }, b[3] = { 0, 0, 0 };
  for(int k = 0; k < trendCount; k++){
    int index = (trendHead + TREND_SECONDS - 1 - k) % TREND_SECONDS;
    double t = -(double)(newest - trendSec[index]);
    double y = trendTemp[index], power = 1;
    for(int n = 0; n < 5; n++){
      s[n] += power;
      if(n < 3) b[n] += y * power;
      power *= t;
    }
  }
  // Normal equations [s0 s1 s2; s1 s2 s3; s2 s3 s4] c = b, Cramer's rule.
  double det = s[0] * (s[2] * s[4] - s[3] * s[3]) - s[1] * (s[1] * s[4] - s[3] * s[2]) + s[2] * (s[1] * s[3] - s[2] * s[2]);
  if(fabs(det) < 1e-9) return false;
  double det1 = s[0] * (b[1] * s[4] - s[3] * b[2]) - b[0] * (s[1] * s[4] - s[3] * s[2]) + s[2] * (s[1] * b[2] - b[1] * s[2]);
  double det2 = s[0] * (s[2] * b[2] - b[1] * s[3]) - s[1] * (s[1] * b[2] - b[1] * s[2]) + b[0] * (s[1] * s[3] - s[2] * s[2]);
  *rate = det1 / det;
  *accel = 2 * det2 / det;
  return true;
}

static double clampOvershootSeconds(double seconds){
  if(isnan(seconds) || seconds < 0) return 0;
  if(seconds > OVERSHOOT_SECONDS_MAX) return OVERSHOOT_SECONDS_MAX;
  return round(seconds);
}

static double clampOvershootMargin(double degrees){
  if(degrees < OVERSHOOT_MARGIN_MIN) return OVERSHOOT_MARGIN_MIN;
  if(degrees > OVERSHOOT_MARGIN_MAX) return OVERSHOOT_MARGIN_MAX;
  return degrees;
}

static double clampPreheatOffset(double degrees){
  if(degrees < PREHEAT_OFFSET_MIN) return PREHEAT_OFFSET_MIN;
  if(degrees > PREHEAT_OFFSET_MAX) return PREHEAT_OFFSET_MAX;
  return degrees;
}

static int clampManualCutoff(int degrees){
  if(degrees < MANUAL_CUTOFF_MIN) return MANUAL_CUTOFF_MIN;
  if(degrees > MANUAL_CUTOFF_MAX) return MANUAL_CUTOFF_MAX;
  return degrees;
}
boolean bloomfinished = false;
boolean brewstart = false;
double bloomTime = 0;
double brewTime = 0;
double startTime = 0;
double elapsedTime = 0;

// ADS1115 inputs: the NTC divider's supply (reference) and its midpoint.
#define ADS_REF_CHANNEL   3
#define ADS_NTC_CHANNEL   0
#define ADS_REF_MARGIN_V  0.0047   // outlier margins of averageADSRead()
#define ADS_NTC_MARGIN_V  0.0188
double refVoltage = 0;     // reference (V)
double resistorFixed = 2000;
// Steinhart-Hart coefficients of the NTC.
double shA=0.9032071364/1000;
double shB=2.086434938/10000;
double shC=1.597510723/10000000;
double ntcValue = 0;   // last NTC divider reading (V), for the outlier filter

double current = 0.0;
int mokaStatus = 0;
bool connected=false;

// Defaults for the WT32-SC01 moka, tuned from recorded brews (the PIDLOG
// serial log, see pidUpdate): preheat from cold to 96 C arrives within 0.3 C
// about 30 s after full power ends, and the step to a 106 C extraction
// overshoots by 0.2-0.7 C. The gains of the PID calibration (P 13.31,
// I 0.00109: Ti = 8 x dead time) sat a degree below the target for minutes.
double defaultp = 21.5;
// I setting: integral gain per degree of (target - room temperature); the
// PID's Ki is scheduled as i * delta (see estimateIntegral).
double defaulti = 0.0028;
double defaultd = 0;

// Earlier defaults {P, I, D}. Saving the settings page stores the values it
// shows, so a device that never changed them may hold one of these: it means
// "the default" and follows the current one.
static const double OLD_DEFAULT_PIDS[][3] = {
  { 13.31, 0.00109, 0 },     // 1.0.4 - 1.0.12
  { 10.2, 0.006, 0.85 },     // 1.0.2 - 1.0.3
  { 40.2, 0.01, 0.085 },     // earlier builds
};

static bool sameValue(double a, double b){
  return fabs(a - b) <= 1e-6 + 1e-4 * fabs(b);
}

double p, i, d;  

double timeWindow =250;
double pidValue;
// Ki starts at 0: estimateIntegral() sets the scheduled value.
AutoPID myPID(&temperature, &target, &pidValue, 0, timeWindow, defaultp, 0, defaultd);

// Set when heating starts from OFF: the PID is reset and preset for the
// target (see INTEGRAL_HOLD_PREHEAT) before its next step, so each brew
// depends only on the target and the room temperature, not on what the brew
// before left accumulated.
static volatile bool pidClearPending = false;
// On every target change of at least TARGET_CHANGE_RESET (preheat -> bloom ->
// extraction, + / - on the screen) and when heating starts from OFF, the PID
// is reset (AutoPID::reset(): integral, last error and step timer) and its
// integral preset so that its share of the output is the power that holds
// the new target: INTEGRAL_HOLD_PREHEAT or _EXTRACT ms of the 250 ms window
// per degree of (target - room temperature), the heat lost to the room growing
// with that difference. Extraction targets range from about 102 to 110 C, so what the
// integral held at one target no longer fits the next; the preset depends on
// the new target only.
// Recorded holding power, in ms of the window per degree of (target - room):
// 0.65 holding 96 C in preheat; while extracting 0.45 at 101.3 C and 0.37 at
// 106 C (1.0.x logs), 0.30 at 101.5 C and 0.33 at 104.4 C (1.1.2 logs). One
// value for both (0.45) started the preheat too low (the climb leaned on P
// and coasted past the target) and the extraction too high (the temperature
// settled 0.5-0.7 C above the target, enough for the overshoot stop): each
// has its own. Near the target the integral corrects the rest.
// While climbing to the new target the integral stays at that preset; it
// accumulates only within INTEGRAL_PAUSE_END of it, so it does not build up
// on the way and overshoot (it grew from 16 % to 31 % of the heater power
// during the climbs to 106 C and overshot by 1.6 C).
// Smaller target changes (a profile following its curve) keep the integral.
#define INTEGRAL_HOLD_PREHEAT    0.65   // preheat, boiling calibration
#define INTEGRAL_HOLD_EXTRACT    0.33   // extraction (bloom and profiles too)
#define TARGET_CHANGE_RESET      1.0
#define INTEGRAL_PAUSE_END       1.5
// The probe reads the boiler about 12 s late, so heat already given keeps
// raising it after the heater backs off (1.1.2: +1.4 C past a 92 C preheat,
// +0.9 C past a 104 C extraction). While rising, the PID sees the temperature
// a few seconds ahead (now + lead x speed, see trendFit) and eases in below
// the target: a slower approach, no overshoot. Falling, it sees the reading
// as is. The full 12 s backed off from 79 C on a 92 C preheat and made the
// fit's noise swing the heater 0-25% at the target, so the lead is shorter
// and capped against a bad fit.
#define PID_LEAD_SECONDS         5
#define PID_LEAD_MAX             4.0
// Last PID step's P and I shares of the output (% of the window) and whether
// the integral was held at its preset (see getPidState).
static volatile float pidLastP = 0, pidLastI = 0;
static volatile bool pidLastPaused = false;
// Ki last given to the PID (for the serial log, see pidUpdate).
static double scheduledKi = 0;

// Room temperature for the PID; 25 C without a valid reading (sensor fault),
// since a NaN would make Ki, and with it the PID output, NaN.
static double pidAmbient(){
  float ambient = getAmbientTemp();
  if(isnan(ambient) || ambient < -20 || ambient > 60) ambient = 25;
  return ambient;
}
static void estimateIntegralFor(double forTarget);
static double heaterScale();

// AutoPID::reset() and the integral preset for the current target (see
// INTEGRAL_HOLD_PREHEAT / _EXTRACT). Ki is scheduled first, so the preset uses the
// gain it will be multiplied by.
static void pidPreset(){
  estimateIntegralFor(target);
  myPID.reset();
  double delta = target - pidAmbient();
  if(delta > 0 && scheduledKi > 0){
    // The heater power that holds the target; with a reduced extraction
    // power the PID has to ask for proportionally more to get it.
    double perDegree = mokaStatus == 2 ? INTEGRAL_HOLD_EXTRACT : INTEGRAL_HOLD_PREHEAT;
    myPID.setIntegral(perDegree * delta / heaterScale() / scheduledKi);
  }
}
// A PID step this long after the last one counts as a resume (see pidUpdate).
#define PID_RESUME_MS 2000

Preferences MokaPreferences;

// Handle of the running brewTimer task, NULL when it is not running.
static TaskHandle_t brewTimerTask = NULL;

// Boiling calibration (see calibrateBoiling): preheat drives to
// MAX_HEATING_TARGET, past the preheat limit, until the water boils.
static volatile bool calibrationHeating = false;

// Extraction driven by a saved profile (see profileBrewOn): the PID follows
// profileTarget instead of the bloom and boiling targets.
static volatile bool profileBrew = false;
static volatile double profileTarget = 0;
// End-of-brew checks of an extraction (see checkBrewEnd). targetReached: the
// temperature has crossed the current target from below since it was set;
// seenBelowTarget: a reading below it since it was set.
static bool targetReached = false;
static bool seenBelowTarget = false;
static double reachedTarget = NAN;               // target targetReached refers to
static volatile int brewStopReason = BREW_STOP_NONE;   // why the last extraction ended

// ---- Time limits ----------------------------------------------------------
// A preheat or an extraction switches the moka OFF after this many minutes
// (0 = no limit), so a forgotten pot does not keep heating.
#define TIME_LIMIT_MIN_MINUTES 1.0
#define TIME_LIMIT_MAX_MINUTES 60.0
double preheatLimitMinutes = 5;
double brewLimitMinutes = 5;
static volatile uint32_t statusSinceMs = 0;   // when the current status started
// At the extraction limit the screen (and the brew page) asks first
// (brewLimitAsk): "+30 s" gives brewLimitExtendSeconds more (then it asks
// again), "Manual" hands the brew over (no time limit or automatic stops
// until it is switched off), "Stop" or no answer in TIME_LIMIT_ANSWER_MS ends
// it.
bool brewLimitAsk = true;
double brewLimitExtendSeconds = 30;
#define TIME_LIMIT_ANSWER_MS 10000
#define TIME_LIMIT_EXTEND_MIN 10.0
#define TIME_LIMIT_EXTEND_MAX 600.0
static volatile uint32_t limitAskSinceMs = 0;   // asking since (0: not asking)
static volatile int limitAnswer = 0;            // TIME_LIMIT_* answer, 0 none yet
static uint32_t limitExtraMs = 0;               // added by "+30 s"
// "Manual": the rest of this extraction has no time limit and no automatic
// stops (they only log). Cleared by any status change.
static volatile bool manualTakeover = false;

static double clampTimeLimit(double minutes){
  if(isnan(minutes) || minutes <= 0) return 0;
  if(minutes < TIME_LIMIT_MIN_MINUTES) return TIME_LIMIT_MIN_MINUTES;
  if(minutes > TIME_LIMIT_MAX_MINUTES) return TIME_LIMIT_MAX_MINUTES;
  return minutes;
}

// ---- Low water detection --------------------------------------------------
// The boiler's heat balance: C dT/dt = P u - k (T - Ta), u = heater duty. Less
// water means a smaller heat capacity C, so the heating gain a = P/C (C/s at
// full power) grows. a is fitted continuously (recursive least squares over
// WATER_WINDOW_MS windows of dT = a * sum(u dt) - b * sum((T - Ta) dt)); its
// ratio to the value at the start of the extraction, a/a0, estimates how much
// faster the boiler heats than when it was full.
#define WATER_WINDOW_MS        5000
#define WATER_FORGETTING       0.9      // per window: about the last 50 s count
#define WATER_REF_WINDOWS      6        // windows (30 s) to learn a0 without a preheat
#define WATER_HIGH_WINDOWS     2        // ratio above the limit for 2 windows (10 s)
#define FREE_HEATING_RATE      0.4      // C/s rise...
#define FREE_HEATING_DUTY      0.2      // ...with less than 20 % duty: nothing left to heat
// Gain ratio that ends an extraction (0 = off). Saved in Preferences. Off by
// default until tuned with logged brews: in a simulation the pot's metal
// holds about as much heat as the water (an empty boiler only heats ~x2
// faster), a steadily held temperature shows no change at all, and probe lag
// makes the estimate drift.
double lowWaterRatio = 0;
// Low water stops wait until the target has been held this long (s), and
// "can't reach the target" means this far below it (C).
double lowWaterHoldSeconds = 30;
double lowWaterBelow = 1.0;
#define LOW_WATER_HOLD_MAX   600
#define LOW_WATER_BELOW_MIN  0.5
#define LOW_WATER_BELOW_MAX  10.0
// The end conditions, on or off (saved). Off, a condition still logs what it
// would have done ("Brew would end (stop off)"), for tuning. Both on until
// switched off (settings page, or the screen's Info -> Advanced).
bool overshootStopOn = true;
bool lowWaterStopOn = true;
// Gain ratio the serial log reports as low water when lowWaterRatio is 0.
#define LOW_WATER_GAIN_LOG 1.3
// Heater power while preheating and extracting, % of the full heater (saved
// in Preferences): every heater pulse of the PID is shortened to this share,
// as if the heater were that much weaker. 100 = full power. Calibrations and
// manual power are not affected. A replayed profile uses the power it was
// brewed with instead (profileHeaterPower).
double heaterPower = 100;
#define HEATER_POWER_MIN 10.0
#define HEATER_POWER_MAX 100.0
// Heater power of the profile being replayed; 0 = none (use heaterPower).
static volatile double profileHeaterPower = 0;
#define LOW_WATER_RATIO_MIN 1.2
#define LOW_WATER_RATIO_MAX 5.0

static volatile float heaterDuty = 0;     // on-time fraction of the last window
// Sum of heaterDuty over the process cycles since the last getHeaterAverage().
static float heaterDutySum = 0;
static uint32_t heaterDutyCount = 0;
static portMUX_TYPE heaterAverageLock = portMUX_INITIALIZER_UNLOCKED;
static double waterTheta[2] = { 0, 0 };   // a, b
static double waterP[2][2];
static int waterWindows = 0;              // fitted windows since the reset
static double windowU = 0, windowL = 0, windowStartTemp = NAN, windowTarget = NAN;
static uint32_t windowStartMs = 0, windowLastMs = 0;
static double gainRef = NAN;              // a0
static double refSum = 0;
static int refCount = 0;
static int highWindows = 0;
static volatile float waterGainRatio = NAN;

// PID calibration target = boiling point + this. Saved in Preferences.
#define PID_TUNE_OFFSET_MIN  -15.0
#define PID_TUNE_OFFSET_MAX  0.0
double pidTuneOffset = -5;

static double clampPidTuneOffset(double degrees){
  if(degrees < PID_TUNE_OFFSET_MIN) return PID_TUNE_OFFSET_MIN;
  if(degrees > PID_TUNE_OFFSET_MAX) return PID_TUNE_OFFSET_MAX;
  return degrees;
}

static double clampHeaterPower(double percent){
  if(isnan(percent)) return HEATER_POWER_MAX;
  if(percent < HEATER_POWER_MIN) return HEATER_POWER_MIN;
  if(percent > HEATER_POWER_MAX) return HEATER_POWER_MAX;
  return percent;
}

static double clampLowWaterHold(double seconds){
  if(isnan(seconds) || seconds < 0) return 0;
  if(seconds > LOW_WATER_HOLD_MAX) return LOW_WATER_HOLD_MAX;
  return round(seconds);
}

static double clampLowWaterBelow(double degrees){
  if(isnan(degrees) || degrees < LOW_WATER_BELOW_MIN) return LOW_WATER_BELOW_MIN;
  if(degrees > LOW_WATER_BELOW_MAX) return LOW_WATER_BELOW_MAX;
  return degrees;
}

static double clampLowWaterRatio(double ratio){
  if(ratio <= 0) return 0;
  if(ratio < LOW_WATER_RATIO_MIN) return LOW_WATER_RATIO_MIN;
  if(ratio > LOW_WATER_RATIO_MAX) return LOW_WATER_RATIO_MAX;
  return ratio;
}

// New preheat or brew: the fit starts over.
static void waterReset(){
  waterTheta[0] = waterTheta[1] = 0;
  waterP[0][0] = waterP[1][1] = 1e4;
  waterP[0][1] = waterP[1][0] = 0;
  waterWindows = 0;
  windowStartTemp = NAN;
  gainRef = NAN;
  refSum = 0;
  refCount = 0;
  highWindows = 0;
  waterGainRatio = NAN;
}

// Extraction starts: a0 is the gain fitted during the preheat, or (without
// one) the average of the first WATER_REF_WINDOWS windows.
static void waterExtractionStart(){
  gainRef = (waterWindows >= WATER_REF_WINDOWS && waterTheta[0] > 0) ? waterTheta[0] : NAN;
  refSum = 0;
  refCount = 0;
  highWindows = 0;
  waterGainRatio = NAN;
}

// One recursive least squares step: y = theta . x.
static void waterFit(double x0, double x1, double y){
  double px0 = waterP[0][0] * x0 + waterP[0][1] * x1;
  double px1 = waterP[1][0] * x0 + waterP[1][1] * x1;
  double denominator = WATER_FORGETTING + x0 * px0 + x1 * px1;
  if(denominator <= 0) return;
  double k0 = px0 / denominator, k1 = px1 / denominator;
  double error = y - (waterTheta[0] * x0 + waterTheta[1] * x1);
  waterTheta[0] += k0 * error;
  waterTheta[1] += k1 * error;
  double xp0 = x0 * waterP[0][0] + x1 * waterP[1][0];
  double xp1 = x0 * waterP[0][1] + x1 * waterP[1][1];
  waterP[0][0] = (waterP[0][0] - k0 * xp0) / WATER_FORGETTING;
  waterP[0][1] = (waterP[0][1] - k0 * xp1) / WATER_FORGETTING;
  waterP[1][0] = (waterP[1][0] - k1 * xp0) / WATER_FORGETTING;
  waterP[1][1] = (waterP[1][1] - k1 * xp1) / WATER_FORGETTING;
}

// Called after each PID window while preheating or extracting. Returns true
// (once per window) with the window's mean rise rate and duty filled in.
static bool waterEstimateStep(double *rate, double *duty){
  uint32_t now = millis();
  float ambient = getAmbientTemp();
  if(isnan(ambient) || ambient < -20 || ambient > 60) ambient = 25;
  if(isnan(windowStartTemp)){
    windowStartTemp = current;
    windowTarget = target;
    windowStartMs = windowLastMs = now;
    windowU = windowL = 0;
    return false;
  }
  double dt = (now - windowLastMs) / 1000.0;
  windowLastMs = now;
  windowU += heaterDuty * dt;
  windowL += (current - ambient) * dt;
  if(now - windowStartMs < WATER_WINDOW_MS) return false;

  double seconds = (now - windowStartMs) / 1000.0;
  double rise = current - windowStartTemp;
  // A target change (bloom -> boil, a profile step) jumps the duty: skipped.
  if(target == windowTarget){
    waterFit(windowU, -windowL, rise);
    waterWindows++;
  }
  *rate = rise / seconds;
  *duty = windowU / seconds;
  windowStartTemp = current;
  windowTarget = target;
  windowStartMs = now;
  windowU = windowL = 0;

  if(mokaStatus == 2){
    if(isnan(gainRef) && waterTheta[0] > 0 && waterWindows > 0){
      refSum += waterTheta[0];
      if(++refCount >= WATER_REF_WINDOWS) gainRef = refSum / refCount;
    }
    if(!isnan(gainRef) && gainRef > 0) waterGainRatio = waterTheta[0] / gainRef;
  }
  // For tuning the low water stop (lowWaterRatio) from logged brews:
  // WATERLOG,<ms>,<mode>,<temp>,<target>,<C/s>,<duty>,<a>,<b>,<a0>,<a/a0>,<windows>
  brewLogf("WATERLOG,%lu,%d,%.2f,%.2f,%.3f,%.3f,%.5f,%.6f,%.5f,%.2f,%d\n",
                (unsigned long)now, mokaStatus, current, target, *rate, *duty,
                waterTheta[0], waterTheta[1], gainRef, (double)waterGainRatio, waterWindows);
  return true;
}

static void endBrew(int reason, const char *why){
  brewLogf("Brew ended: %s\n", why);
  setMokaStatus(0);
  brewStopReason = reason;
  beepBrewEnd();
}

// An end condition: ends the brew, or, switched off in the settings, only
// logs it. True when the brew ended.
static bool stopBrew(int reason, bool enabled, const char *why){
  if(enabled && !manualTakeover){
    endBrew(reason, why);
    return true;
  }
  brewLogf("Brew would end (%s): %s\n", manualTakeover ? "manual" : "stop off", why);
  return false;
}

// Checked every cycle, whatever the temperature reading: a preheat (not the
// boiling calibration's) or an extraction (not a profile replay, which ends at
// its saved length) that has run for its limit ends.
// Preheat ready (the screen's READY and filled EXTRACT button, the
// preheat-ready sound): only once the temperature reaches the target itself;
// it then stays ready down to PREHEAT_READY_MARGIN below the target. Below
// that it is preheating again until the target is reached again. The sound
// plays the first time only, once per preheat. Not for the boiling
// calibration.
#define PREHEAT_READY_MARGIN 0.4
static volatile bool preheatReady = false;

static void checkPreheatReady(){
  static bool signalled = false;
  if(mokaStatus != 1 || calibrationHeating || current <= -50){
    preheatReady = false;
    if(mokaStatus != 1 || calibrationHeating) signalled = false;
    return;
  }
  double target = getTargetHeatingTemp();
  if(!preheatReady && current >= target){
    preheatReady = true;
    if(!signalled){
      signalled = true;
      beepPreheatReady();
    }
  }
  else if(preheatReady && current < target - PREHEAT_READY_MARGIN){
    preheatReady = false;
  }
}

bool isPreheatReady(){ return preheatReady; }

static void checkTimeLimits(){
  double limit = 0;
  int reason = BREW_STOP_NONE;
  if(mokaStatus == 1 && !calibrationHeating){ limit = preheatLimitMinutes; reason = BREW_STOP_PREHEAT_TIME; }
  else if(mokaStatus == 2 && !profileBrew){ limit = brewLimitMinutes; reason = BREW_STOP_BREW_TIME; }
  if(limit <= 0) return;
  uint32_t elapsed = millis() - statusSinceMs;
  uint32_t limitMs = (uint32_t)(limit * 60000.0) + (reason == BREW_STOP_BREW_TIME ? limitExtraMs : 0);
  if(reason == BREW_STOP_BREW_TIME && manualTakeover) return;
  if(limitAskSinceMs == 0 && elapsed < limitMs) return;
  // Extraction: ask on the screen first.
  if(reason == BREW_STOP_BREW_TIME && brewLimitAsk){
    if(limitAskSinceMs == 0){
      limitAnswer = 0;
      limitAskSinceMs = millis() | 1;
      brewLogf("Time limit: asking whether the brew goes on (%.0f min)\n", elapsed / 60000.0);
      beepQuestion();
      return;
    }
    if(limitAnswer == TIME_LIMIT_EXTEND){
      limitAskSinceMs = 0;
      limitAnswer = 0;
      limitExtraMs = elapsed + (uint32_t)(brewLimitExtendSeconds * 1000.0) - (uint32_t)(limit * 60000.0);
      brewLogf("Time limit: %.0f s more, then it asks again\n", brewLimitExtendSeconds);
      return;
    }
    if(limitAnswer == TIME_LIMIT_MANUAL){
      limitAskSinceMs = 0;
      limitAnswer = 0;
      manualTakeover = true;
      brewLogf("MANUAL,%lu,switched to manual at the time limit: no time limit or automatic stops for the rest "
               "of this brew\n", (unsigned long)millis());
      return;
    }
    if(limitAnswer == TIME_LIMIT_STOP){
      endBrew(reason, "extraction time limit (stopped on the screen)");
      return;
    }
    if(millis() - limitAskSinceMs < TIME_LIMIT_ANSWER_MS) return;
    endBrew(reason, "extraction time limit (no answer in 10 s)");
    return;
  }
  char why[48];
  snprintf(why, sizeof(why), "%s time limit (%.0f min)", reason == BREW_STOP_PREHEAT_TIME ? "preheat" : "extraction", limit);
  endBrew(reason, why);
}

// End of an extraction (normal or profile), checked after each PID window:
//  1. gain ratio a/a0 above lowWaterRatio for WATER_HIGH_WINDOWS windows
//     (log only);
//  2. free heating: rising fast with almost no heater duty (log only);
//  4. can't hold the target (or, never having reached it, can't reach it:
//     see CANT_REACH_*): more than lowWaterBelow below it, the heater at
//     CANT_HOLD_RATIO times the power that held the target while coffee
//     flowed (learned each brew) or more, and falling, for
//     UNREACHABLE_MS. (The integral winds up meanwhile, so the live holding
//     power is no reference.)
//     A boiler out of water can't build pressure, so it can't get hot
//     enough (1.1.2 brews: 102.2 C for a 104 C target, 100.4 C for 102 C,
//     the heater at twice its holding power). Can't tell for targets within
//     about a degree of boiling.
//  3. overshoot: once the target is reached, more than overshootMargin above
//     it for more than half of the last overshootSeconds, while the
//     temperature is not settling by itself (see the trend above: falling,
//     or braking hard towards a peak, holds the stop; it is checked again
//     every cycle).
// "Reached" after every target change (bloom -> boil, a step of a profile,
// the target buttons): on a step up, the temperature crossing the new target
// from below; on a step down, staying within the overshoot margin of it for
// ARM_SETTLE_MS (it has settled there). Until then rules 2 and 3 are off.
// Rules 3 and 4 (and pressure gone below) end the brew only while switched
// on (overshootStopOn, lowWaterStopOn); off, they log what they would have
// done. Rules 1, 2 and 4 (and the heat balance) wait until lowWaterHoldSeconds after the
// temperature crossed the target (or started at or above it): before that
// the arrival and the first seconds of flow look like a boiler running dry.
// Rule 1 only logs: the gain estimate drifts during long holds.
// After lowering the target: how long the temperature has to stay within
// the overshoot margin of it before the overshoot stop is armed again.
#define ARM_SETTLE_MS 20000
#define UNREACHABLE_MS    10000   // can't hold the target this long: no water
#define CANT_HOLD_RATIO   1.8     // heater x the learned holding power
#define HOLD_LEARN_BAND   0.3     // C around the target: learns the holding power
#define HOLD_LEARN_RATE   0.03    // C/s: ...while steadier than this
#define HOLD_LEARN_MIN    10      // seconds learned before rule 4 can fire
// Only while the temperature falls: still rising (even slowly) it may be
// climbing to the target or recovering, which ended brews too early.
#define CANT_HOLD_FALL    0.0     // C/s
// Before the target was ever reached (a boiler started without enough water
// never gets there): at least this far below it, the heater at this many
// times the holding power preset, lowWaterHoldSeconds after the target was
// set (the start dip is over by then). 2026-12-22, an empty boiler: stuck at
// 102 C for a 104 C target, the heater at x2.8.
#define CANT_REACH_BELOW  1.0     // C
#define CANT_REACH_RATIO  2.0

// Heat balance (pressure gone ends the brew as low water, with the low water
// stop on; water out and the heat drop below only log): while coffee flows, the
// water leaving
// carries heat away, and the PID holds the target with about its holding
// power (the integral). The end of the water shows as:
//  - water out: the temperature rises (and speeds up) while the PID has cut
//    the heater below its holding power, HEAT_RISE_ABOVE over the target;
//  - pressure gone: once the target was reached, it falls fast (and speeds
//    up) below the target.
// Each for HEAT_END_SECONDS in a row (see trendFit). On the 1.1.2 brews of
// 2026-12-14 these flagged both water-out ends (+0.045 and +0.27 C/s), a
// choked puck and a pressure collapse (-0.20 C/s), and nothing while coffee
// flowed or the temperature coasted to the target (slowing down).
#define HEAT_RISE_RATE     0.03    // C/s
// Water out only this far above the target: arriving at it, the PID (with
// its lead) cuts the heater below its holding power while the temperature
// still climbs a little (2026-12-22: +0.2 C, four false stops before the
// coffee even came out); every real end went 0.3-0.8 C above it.
#define HEAT_RISE_ABOVE    0.3     // C
#define HEAT_FALL_RATE    -0.08    // C/s
#define HEAT_END_SECONDS   5
// Heat drop (log only too): the heat the water carries away, estimated each
// second as what the heater gives (its duty, delayed like the probe, times
// about 0.5 C/s at full power) minus what stays (the temperature's speed).
// While coffee flows it holds a level of its own (0.05-0.25 C/s, more with
// a coarser grind); when the water runs out it drops to about 0. The level
// is learned only from steady seconds (a climb fools the delayed duty), and
// the drop is relative to it, so it works below the target and at any grind.
#define HEAT_GAIN          0.5     // C/s at full duty
#define HEAT_LAG_SECONDS   12.0    // the probe's delay
#define HEAT_AVG_SECONDS   5.0     // smoothing of the estimate
#define HEAT_BASE_SECONDS  60.0    // how fast the level follows a fall
#define HEAT_ARM_SECONDS   20      // after the extraction starts
#define HEAT_STEADY_RATE   0.08    // C/s: steadier than this sets the level
#define HEAT_STEADY_MIN    10      // steady seconds before it can fire
#define HEAT_BASE_MIN      0.03    // C/s: a lower level is no flow at all
#define HEAT_DROP_FRACTION 0.35

// True (with the reason in why) when the brew should end.
static bool checkHeatBalance(bool allowStop, char *why, size_t whySize){
  static uint32_t lastSecond = 0, startSecond = 0;
  static int riseSeconds = 0, fallSeconds = 0, steadySeconds = 0, dropSeconds = 0;
  static bool reported = false, dropReported = false;
  static double dutyLag = 0, lossAvg = NAN, lossBase = 0;
  uint32_t second = millis() / 1000;
  if(second == lastSecond) return false;
  if(second - lastSecond > 5){   // a new brew (not checked while OFF)
    riseSeconds = fallSeconds = steadySeconds = dropSeconds = 0;
    reported = dropReported = false;
    startSecond = second;
    dutyLag = heaterDuty;
    lossAvg = NAN;
    lossBase = 0;
  }
  lastSecond = second;
  dutyLag += (heaterDuty - dutyLag) / HEAT_LAG_SECONDS;
  double rate = NAN, accel = NAN;
  if(!trendFit(&rate, &accel) || current < -50){
    riseSeconds = fallSeconds = dropSeconds = 0;
    return false;
  }
  double loss = HEAT_GAIN * dutyLag - rate;
  lossAvg = isnan(lossAvg) ? loss : lossAvg + (loss - lossAvg) / HEAT_AVG_SECONDS;
  if(second - startSecond >= HEAT_ARM_SECONDS){
    if(fabs(rate) < HEAT_STEADY_RATE){
      steadySeconds++;
      lossBase = steadySeconds == 1 ? lossAvg : fmax(lossAvg, lossBase + (lossAvg - lossBase) / HEAT_BASE_SECONDS);
    }
    bool drop = steadySeconds >= HEAT_STEADY_MIN && lossBase >= HEAT_BASE_MIN && lossAvg < HEAT_DROP_FRACTION * lossBase;
    dropSeconds = drop ? dropSeconds + 1 : 0;
    if(!dropReported && dropSeconds >= HEAT_END_SECONDS){
      dropReported = true;
      brewLogf("Brew would end (log only): heat drop, water out (%.2f C, carried %.3f C/s, flowing %.3f C/s, %+.3f C/s, %lu s)\n",
                    current, lossAvg, lossBase, rate, (unsigned long)(second - startSecond));
    }
  }
  double hold = scheduledKi * myPID.getIntegral();
  bool rising = rate > HEAT_RISE_RATE && accel > 0 && pidValue < hold && current >= target + HEAT_RISE_ABOVE;
  // Armed by the caller (allowStop: the target was held long enough), so a
  // restart above the target counts too, unlike targetReached.
  bool falling = rate < HEAT_FALL_RATE && accel < 0 && current < target;
  riseSeconds = rising ? riseSeconds + 1 : 0;
  fallSeconds = falling ? fallSeconds + 1 : 0;
  // Water out only logs: past the target that is the overshoot stop's job.
  static bool riseReported = false;
  if(riseSeconds == 0) riseReported = false;
  if(!riseReported && riseSeconds >= HEAT_END_SECONDS){
    riseReported = true;
    brewLogf("Brew would end (log only): water out (%.2f C, %+.3f C/s, heater %.0f %% of holding)\n",
                  current, rate, hold > 0 ? 100.0 * pidValue / hold : 0.0);
  }
  // Pressure gone: the boiler can't hold its pressure any more.
  if(allowStop && !reported && fallSeconds >= HEAT_END_SECONDS){
    reported = true;
    snprintf(why, whySize, "low water (pressure gone: %.1f C, %+.2f C/s)", current, rate);
    return true;
  }
  return false;
}

static void checkBrewEnd(bool windowDone, double rate, double duty){
  // After a target change the stop is armed again: on a step up once the
  // temperature crosses the new target from below; on a step down (the
  // boiler cools, and the PID swings around the new target while it settles,
  // which a dry boiler cannot cause) once it has stayed within the margin of
  // the new target for ARM_SETTLE_MS. Invalid readings (-127) count as
  // neither.
  static bool stepDown = false;
  static uint32_t settledSince = 0;
  // When the temperature got to the target (0: not yet): crossing it from
  // below, or already at or above it when the extraction or target started.
  static uint32_t achievedSince = 0;
  static bool achievedFirst = true, achievedBelow = false;
  static uint32_t belowSince = 0;
  static double holdLearned = NAN;      // PID output (ms) that held the target
  static int holdLearnedSeconds = 0;
  static uint32_t holdLastSecond = 0;
  static double holdPreset = NAN;       // the PID's holding preset for the target
  static uint32_t targetSetMs = 0;
  if(target != reachedTarget){
    holdLearned = NAN;
    holdLearnedSeconds = 0;
    holdPreset = NAN;
    targetSetMs = millis();
    stepDown = !isnan(reachedTarget) && target < reachedTarget;
    settledSince = 0;
    achievedSince = 0;
    achievedFirst = true;
    achievedBelow = false;
    belowSince = 0;
    targetReached = false;
    seenBelowTarget = false;
    reachedTarget = target;
    overshootWindowReset();
  }
  if(achievedSince == 0 && current > -50){
    if(current < target) achievedBelow = true;
    else if(achievedBelow || achievedFirst) achievedSince = millis() | 1;
    achievedFirst = false;
  }
  bool lowWaterArmed = achievedSince != 0 &&
                       millis() - achievedSince >= (uint32_t)(lowWaterHoldSeconds * 1000.0);
  if(windowDone && lowWaterArmed){
    float ratio = waterGainRatio;
    double gainLimit = lowWaterRatio > 0 ? lowWaterRatio : LOW_WATER_GAIN_LOG;
    highWindows = (!isnan(ratio) && ratio > gainLimit) ? highWindows + 1 : 0;
    // Log only: the gain estimate drifts during long holds and ended
    // brews with water left (2026-12-22, x1.3 and x1.6 on a flat 104 C).
    static bool gainReported = false;
    if(highWindows == 0) gainReported = false;
    if(highWindows >= WATER_HIGH_WINDOWS && !gainReported){
      gainReported = true;
      brewLogf("Brew would end (log only): low water (gain x%.1f)\n", ratio);
    }
    // Free heating only logs: low water ends a brew only while the
    // temperature falls (rising, it is the overshoot stop's job, and a climb
    // to the target looked the same).
    static bool freeReported = false;
    bool freeHeating = targetReached && rate > FREE_HEATING_RATE && duty < FREE_HEATING_DUTY;
    if(!freeHeating) freeReported = false;
    else if(!freeReported){
      freeReported = true;
      brewLogf("Brew would end (log only): low water, free heating (%.2f C/s at %.0f %% duty)\n", rate, duty * 100);
    }
  }
  char heatWhy[96];
  if(checkHeatBalance(lowWaterArmed, heatWhy, sizeof(heatWhy))){
    if(stopBrew(BREW_STOP_LOW_WATER, lowWaterStopOn, heatWhy)) return;
  }
  // Rule 4, once a second: learns the holding power while the temperature
  // sits at the target, then watches for the heater far above it without
  // the temperature coming back.
  // The PID was preset for this target in the same cycle (pidUpdate runs
  // first), so its integral share is the holding power it expects.
  if(isnan(holdPreset)) holdPreset = scheduledKi * myPID.getIntegral();
  uint32_t nowSecond = millis() / 1000;
  if(current > -50 && nowSecond != holdLastSecond){
    holdLastSecond = nowSecond;
    double trendRate = NAN, trendAccel = NAN;
    if(trendFit(&trendRate, &trendAccel)){
      bool cantHold = false, cantReach = false;
      if(achievedSince != 0){
        if(fabs(current - target) <= HOLD_LEARN_BAND && fabs(trendRate) < HOLD_LEARN_RATE){
          holdLearned = isnan(holdLearned) ? pidValue : holdLearned + (pidValue - holdLearned) / 20.0;
          holdLearnedSeconds++;
        }
        cantHold = lowWaterArmed && holdLearnedSeconds >= HOLD_LEARN_MIN && holdLearned > 0 &&
                   current < target - lowWaterBelow && pidValue >= CANT_HOLD_RATIO * holdLearned &&
                   trendRate < CANT_HOLD_FALL;
      }
      else{
        cantReach = millis() - targetSetMs >= (uint32_t)(lowWaterHoldSeconds * 1000.0) &&
                    holdPreset > 0 && current < target - fmax(lowWaterBelow, CANT_REACH_BELOW) &&
                    pidValue >= CANT_REACH_RATIO * holdPreset && trendRate < CANT_HOLD_FALL;
      }
      // Switched off, reported once until the condition clears.
      static bool cantReported = false;
      if(cantHold || cantReach){
        if(belowSince == 0) belowSince = millis() | 1;
        if(millis() - belowSince >= UNREACHABLE_MS && !cantReported){
          char why[96];
          snprintf(why, sizeof(why), "low water (can't %s %.1f C: %.1f C, heater x%.1f, %+.3f C/s)",
                   cantHold ? "hold" : "reach", target, current,
                   pidValue / (cantHold ? holdLearned : holdPreset), trendRate);
          if(stopBrew(BREW_STOP_LOW_WATER, lowWaterStopOn, why)){
            belowSince = 0;
            return;
          }
          cantReported = true;
        }
      }
      else{
        belowSince = 0;
        cantReported = false;
      }
    }
  }
  if(!targetReached){
    bool valid = current > -50;
    if(stepDown){
      if(valid && fabs(current - target) <= overshootMargin){
        if(settledSince == 0) settledSince = millis() | 1;
        if(millis() - settledSince >= ARM_SETTLE_MS) targetReached = true;
      }
      else settledSince = 0;
    }
    else if(valid){
      if(current < target) seenBelowTarget = true;
      else if(seenBelowTarget) targetReached = true;   // crossed from below
    }
  }
  else{
    bool above = current > target + overshootMargin;
    int window = (int)overshootSeconds;
    int secondsAbove = overshootWindowAdd(above, window);
    static bool settlingReported = false;
    static bool overshootReported = false;   // switched off: logged once per excursion
    if(above && (window == 0 || secondsAbove * 2 > window)){
      double rate = NAN, accel = NAN;
      bool trend = trendFit(&rate, &accel);
      if(trend && (rate < OVERSHOOT_RISE || accel < TREND_DECELERATING)){
        // Above the margin but not climbing fast (resting there, settling
        // after lowering the target, or braking as it coasts past it): not
        // a boiler running dry. Checked again next cycle, the window keeps
        // counting.
        if(!settlingReported){
          brewLogf("Overshoot stop held: settling (%.3f C/s, %.4f C/s2)\n", rate, accel);
          settlingReported = true;
        }
        return;
      }
      char why[128];
      snprintf(why, sizeof(why), "overshoot (%.1f C > %.1f + %.1f C, %d of the last %d s, %+.3f C/s, %+.4f C/s2)",
               current, target, overshootMargin, secondsAbove, window, rate, accel);
      settlingReported = false;
      if(overshootStopOn && !manualTakeover){
        overshootWindowReset();
        endBrew(BREW_STOP_OVERSHOOT, why);
      }
      else if(!overshootReported){
        overshootReported = true;
        brewLogf("Brew would end (%s): %s\n", manualTakeover ? "manual" : "stop off", why);
      }
    }
    else{
      settlingReported = false;
      overshootReported = false;
    }
  }
}

int getrelayStatus(int status){
  if (status == LOW){
    if(RelayActivationValue == LOW)
      return HIGH;
    else
      return LOW;
  }
  else{
    if(RelayActivationValue == LOW)
      return LOW;
    else
      return HIGH;
  }
}

// Mean of `samples` conversions of input `id`, in raw counts (NAN when none
// could be read). With ref > 0 (V), a sample more than margin (V) away from it
// is read again once. Volts are turned into counts at the current gain
// (toVoltage(1): volts per count), so the filter is the same at any range.
  double averageADSRead(uint16_t id, int samples, double marginVolts, double refVolts){
    double voltsPerCount = ads.toVoltage(1);
    double margin = voltsPerCount > 0 ? marginVolts / voltsPerCount : 0;
    double ref = voltsPerCount > 0 ? refVolts / voltsPerCount : 0;
    // Signed: readings near 0 V can be slightly negative, which wrapped the
    // old unsigned sum (e.g. "result average: 429496728").
    int32_t average = 0;
    int16_t aux = 0;
    ads.setMode(0);
    ads.requestADC(id);
    //ads.startADCReading(id, /*continuous=*/true);
    vTaskDelay( pdMS_TO_TICKS( 30));//delay(10);
    boolean retry =false;
    int valid = 0;
    for (uint8_t i = 0; i < samples; i++) {
      // Skip samples whose I2C read failed (the library reports it through
      // getError(); the catch is only a last resort).
      bool ok = false;
      try{
        aux = ads.getValue();
        ok = ads.getError() == ADS1X15_OK;
      } catch (...){}
      if(ok){
        if((aux > ref + margin || aux < ref - margin) && ref > 0 && retry == false){
          i--;
          retry = true;
        }
        else{
          retry = false;
          average += aux;
          valid++;
        }
      }

      vTaskDelay( pdMS_TO_TICKS( 17));//delay(10);
    }
    // No valid sample: NAN, the caller skips this reading.
    if(valid == 0) return NAN;
    Serial.print("result  average: ");
    Serial.println((double)average/valid);
    return (double)average/valid;
  }

void updateSensors(void *param){
  
   //ads.startADCReading(0, true);
     TickType_t xLastWakeTime = xTaskGetTickCount();
const TickType_t xFrequency = pdMS_TO_TICKS(150);
BaseType_t xWasDelayed;
  while(true){
      try{
      int16_t raw = ads.readADC(ADS_REF_CHANNEL);
      if(ads.getError() == ADS1X15_OK){
        refVoltage = ads.toVoltage(1)*raw;
      }
      updateTempNTC();
      } catch (...){}
    //vTaskDelay(pdMS_TO_TICKS(50));
    xWasDelayed = xTaskDelayUntil( &xLastWakeTime, xFrequency );
  }
}

void getAmbientData(void *param){

    // Initialise the xLastWakeTime variable with the current time.
TickType_t xLastWakeTime = xTaskGetTickCount();
const TickType_t xFrequency = pdMS_TO_TICKS(2000);
BaseType_t xWasDelayed;
  while(true){
        updateCurrentPressure();
        // Ambient temperature too: the PID task reads it from a variable.
        updateAmbientTemp();
        xWasDelayed = xTaskDelayUntil( &xLastWakeTime, xFrequency );
  }
}

void recoverPid(){
  p = MokaPreferences.getFloat("savedP", defaultp);
  // New key: the old "savedI" held a plain Ki (e.g. 0.00075), which as a
  // per-degree factor would almost disable the integral.
  i = MokaPreferences.getFloat("kiPerDegree", defaulti);
  d = MokaPreferences.getFloat("savedD", defaultd);
  for(size_t k = 0; k < sizeof(OLD_DEFAULT_PIDS) / sizeof(OLD_DEFAULT_PIDS[0]); k++){
    if(sameValue(p, OLD_DEFAULT_PIDS[k][0]) && sameValue(i, OLD_DEFAULT_PIDS[k][1]) &&
       sameValue(d, OLD_DEFAULT_PIDS[k][2])){
      p = defaultp;
      i = defaulti;
      d = defaultd;
      break;
    }
  }
}
void recoverResistors(){
  resistorFixed = MokaPreferences.getFloat("resistorFixed", resistorFixed);
  //ntcRefResistor = MokaPreferences.getFloat("ntcRefResistor", ntcRefResistor);
  //ntcBeta = MokaPreferences.getFloat("ntcBeta", ntcBeta);
  shA = MokaPreferences.getDouble("shA", shA);
  shB = MokaPreferences.getDouble("shB", shB);
  shC = MokaPreferences.getDouble("shC", shC);
}

void recoverBrewSettings(){
  bloomDefaultTargetTime = MokaPreferences.getFloat("bloomTime", bloomDefaultTargetTime);
  bloomCurrentTargetTime = MokaPreferences.getFloat("bloomTime", bloomCurrentTargetTime);
  bloomOffset = MokaPreferences.getFloat("bloomOffset", bloomOffset);
  // Clamped: a value saved before the limits existed may be out of range.
  manualCutoffAboveBoiling = clampManualCutoff(MokaPreferences.getInt("cutoffAbove", manualCutoffAboveBoiling));
  preheatOffset = clampPreheatOffset(MokaPreferences.getFloat("preheatOffset", preheatOffset));
  overshootMargin = clampOvershootMargin(MokaPreferences.getFloat("overshoot", overshootMargin));
  if(fabs(overshootMargin - OVERSHOOT_MARGIN_OLD_DEFAULT) < 0.01) overshootMargin = OVERSHOOT_MARGIN_MIN;
  overshootSeconds = clampOvershootSeconds(MokaPreferences.getFloat("overshootSec", overshootSeconds));
  preheatLimitMinutes = clampTimeLimit(MokaPreferences.getFloat("preheatLimit", preheatLimitMinutes));
  brewLimitMinutes = clampTimeLimit(MokaPreferences.getFloat("brewLimit", brewLimitMinutes));
  brewLimitAsk = MokaPreferences.getBool("brewLimitAsk", brewLimitAsk);
  brewLimitExtendSeconds = MokaPreferences.getFloat("brewLimitExtS", brewLimitExtendSeconds);
  if(isnan(brewLimitExtendSeconds) || brewLimitExtendSeconds < TIME_LIMIT_EXTEND_MIN ||
     brewLimitExtendSeconds > TIME_LIMIT_EXTEND_MAX) brewLimitExtendSeconds = 30;
  lowWaterRatio = clampLowWaterRatio(MokaPreferences.getFloat("lowWaterRatio", lowWaterRatio));
  lowWaterHoldSeconds = clampLowWaterHold(MokaPreferences.getFloat("lowWaterHold", lowWaterHoldSeconds));
  lowWaterBelow = clampLowWaterBelow(MokaPreferences.getFloat("lowWaterBelow", lowWaterBelow));
  overshootStopOn = MokaPreferences.getBool("overshootStop", overshootStopOn);
  lowWaterStopOn = MokaPreferences.getBool("lowWaterStop", lowWaterStopOn);
  heaterPower = clampHeaterPower(MokaPreferences.getFloat("heaterPower", heaterPower));
  pidTuneOffset = clampPidTuneOffset(MokaPreferences.getFloat("pidTuneOffset", pidTuneOffset));

}

void savePid(double newP, double newI, double newD){
  MokaPreferences.putFloat("savedP", newP);
  MokaPreferences.putFloat("kiPerDegree", newI);
  MokaPreferences.putFloat("savedD", newD);
}
void saveResistorValues(double newR, double newA, double newB, double newC){
  MokaPreferences.putFloat("resistorFixed", newR);
  //MokaPreferences.putFloat("ntcRefResistor", newN);
  //MokaPreferences.putFloat("ntcBeta", newB);
  // Doubles: the coefficients are tiny and need the extra precision.
  MokaPreferences.putDouble("shA", newA);
  MokaPreferences.putDouble("shB", newB);
  MokaPreferences.putDouble("shC", newC);
}

// ADS1115 input range, chosen once at boot from the NTC divider's supply,
// which is wired to input A3 (the "reference"): it starts at +-6.144 V
// (gain 0), enough for a 5 V supply. The reference is read ADS_GAIN_SAMPLES
// times in continuous mode; when at least ADS_GAIN_MIN_IN_RANGE of them are
// valid and under ADS_GAIN_SWITCH_V (a 3.3 V supply), the range moves to
// +-4.096 V (gain 1), whose steps are 1.5x finer (0.125 mV instead of
// 0.1875 mV), so the temperature resolves better. Everything converts with
// toVoltage() at the current gain.
#define ADS_GAIN_SWITCH_V     4.0
#define ADS_GAIN_SAMPLES      20
#define ADS_GAIN_MIN_IN_RANGE 10
#define ADS_GAIN_SAMPLE_MS    5   // > one conversion at 860 SPS (1.2 ms)

static void selectAdsGain(){
  ads.setGain(0);
  ads.setMode(0);                       // continuous
  ads.requestADC(ADS_REF_CHANNEL);
  vTaskDelay(pdMS_TO_TICKS(10));        // first conversion
  int valid = 0, inRange = 0;
  double sum = 0;
  for(int k = 0; k < ADS_GAIN_SAMPLES; k++){
    int16_t raw = ads.getValue();
    if(ads.getError() == ADS1X15_OK){
      double volts = ads.toVoltage(raw);
      sum += volts;
      valid++;
      if(volts < ADS_GAIN_SWITCH_V) inRange++;
    }
    vTaskDelay(pdMS_TO_TICKS(ADS_GAIN_SAMPLE_MS));
  }
  ads.setMode(1);                       // back to single shot, as before
  double mean = valid > 0 ? sum / valid : NAN;
  if(inRange >= ADS_GAIN_MIN_IN_RANGE){
    ads.setGain(1);
    Serial.printf("ADS1115: reference %.3f V (%d of %d reads under %.1f V), range +-4.096 V\n",
                  mean, inRange, ADS_GAIN_SAMPLES, ADS_GAIN_SWITCH_V);
  }
  else{
    Serial.printf("ADS1115: reference %.3f V (%d of %d reads under %.1f V, %d valid), range stays +-6.144 V\n",
                  mean, inRange, ADS_GAIN_SAMPLES, ADS_GAIN_SWITCH_V, valid);
  }
}

void mokaHeaterOff() {
  pinMode(pinHeater, OUTPUT);
#ifdef PIN_HEATER_2
  pinMode(PIN_HEATER_2, OUTPUT);
#endif
  heaterWrite(getrelayStatus(LOW));
}

void mokaInit() {
//Wire.setTimeOut(100);
myPID.setBangBang(12,1);
pinMode(pinHeater, OUTPUT);
#ifdef PIN_HEATER_2
pinMode(PIN_HEATER_2, OUTPUT);
#endif
heaterWrite(getrelayStatus(LOW));
ads.setGain(0);
ads.setDataRate(7);
ads.begin();
selectAdsGain();
prefsLock(); MokaPreferences.begin("my-app", false);
recoverPid();
recoverResistors();
recoverBrewSettings();
MokaPreferences.end(); prefsUnlock(); 
// Ki is scheduled from the target (0 until a mode sets one).
estimateIntegral();
}


// Boiling point (C) at the current ambient pressure; the calibrated boiling
// temperature when no valid pressure reading is available yet.
static float currentBoilingPoint(){
  float pressure = getCurrentPressure();
  if(pressure > 0) return getBoilingTemp(pressure / 100000);
  return getCalibratedTemp();
}

float getBoilingPointNow(){
  return currentBoilingPoint();
}

// Whole degrees (floored), like the targets set with +/-.
float getHeatingLimit(){
  float limit = floorf(currentBoilingPoint() + preheatOffset);
  return limit < MAX_HEATING_TARGET ? limit : MAX_HEATING_TARGET;
}

// ---- PID calibration (status 4) -------------------------------------------
// Step-response tuning (SIMC rules for an integrating process with dead time):
// from water at most PID_TUNE_START_ABOVE_ROOM above the room, the heater runs at full power (the PID is
// bang-bang more than 12 C below its target). The rise from start + 3 C to
// start + 13 C gives the heating rate R (C/s at full power) and, from where
// that line crosses the start temperature, the dead time theta (probe and
// heat-up delay). Then
//   Kc = 1 / (2 R theta)  (per C of error, as a duty fraction)
//   Ti = 8 theta
// in AutoPID's units (output = ms of the 250 ms window): P = 250 Kc,
// Ki = P / Ti, and the I setting is per degree of (target - room): I = Ki /
// (target - room). Td = theta / 2: D = P Td, times 1e6 because AutoPID
// divides its derivative by the step in ms and again by 1000.
// Refinement: those gains bring the water to target - PID_TUNE_REFINE_STEPS *
// PID_TUNE_REFINE_STEP and hold it; then PID_TUNE_REFINE_STEPS steps of
// PID_TUNE_REFINE_STEP up to the target are timed. After each step:
//  - overshoot above PID_TUNE_MAX_OVERSHOOT: P x0.75, integral 30 % slower;
//  - otherwise, settling slower than 4 theta: P x1.25 (at most 2x the computed P);
//  - a step that oscillates (crosses the setpoint 3+ times) drops D to 0.
// D follows P. The gains of the fastest step without overshoot are saved once
// the final step holds within +-PID_TUNE_BAND for PID_TUNE_STABLE_MS.
#define PID_TUNE_START_ABOVE_ROOM 10.0   // C: start condition
#define PID_TUNE_RISE_START  3.0
#define PID_TUNE_RISE_END    13.0
#define PID_TUNE_BAND        0.4
#define PID_TUNE_STABLE_MS   60000UL          // final hold
#define PID_TUNE_STEP_STABLE_MS 30000UL       // a refinement step is settled
#define PID_TUNE_STEP_MAX_MS (8UL * 60 * 1000) // a step that takes longer counts as slow
#define PID_TUNE_TIMEOUT_MS  (45UL * 60 * 1000)
#define PID_TUNE_REFINE_STEPS 3
#define PID_TUNE_REFINE_STEP  1.5
#define PID_TUNE_MAX_OVERSHOOT 0.2

static volatile int pidTuneState = PID_TUNE_IDLE;
static char pidTuneText[64] = "";
static double tuneStartTemp = 0, tuneTargetTemp = 0, savedP = 0, savedI = 0, savedD = 0;
static uint32_t tuneStartMs = 0, tuneRiseMs = 0, tuneStableSince = 0;
// Refinement (see above): step 0 = holding below the target, then 1..STEPS.
static int tuneStep = 0, tuneCrossings = 0, tuneSide = 0;
static double tuneSetpoint = 0, tuneStepMax = 0, tuneTheta = 0, tuneBaseP = 0;
static uint32_t tuneStepStart = 0;
static double bestP = 0, bestI = 0, bestD = 0, bestSettle = -1;

static bool pidTuneRunning(){
  return pidTuneState == PID_TUNE_HEATING || pidTuneState == PID_TUNE_SETTLING;
}

float pidTuneTarget(){
  float limit = floorf(currentBoilingPoint() + pidTuneOffset);
  return limit < MAX_HEATING_TARGET ? limit : MAX_HEATING_TARGET;
}

bool pidTuneReady(){
  float ambient = getAmbientTemp();
  return mokaStatus == 0 && !isnan(current) && current > -127.0 && !isnan(ambient) &&
         current <= ambient + PID_TUNE_START_ABOVE_ROOM;
}

bool pidTuneStart(){
  if(!pidTuneReady()) return false;
  savedP = p;
  savedI = i;
  savedD = d;
  tuneStartTemp = current;
  tuneTargetTemp = pidTuneTarget();
  setMokaStatus(4);
  target = tuneTargetTemp;
  estimateIntegral();
  tuneStartMs = millis();
  tuneRiseMs = 0;
  tuneStableSince = 0;
  pidTuneState = PID_TUNE_HEATING;
  snprintf(pidTuneText, sizeof(pidTuneText), "PID: heating, measuring");
  Serial.printf("PID calibration: from %.1f C to %.0f C\n", current, tuneTargetTemp);
  return true;
}

// Cancelled or failed: the previous gains come back.
static void pidTuneFail(const char *why){
  if(!pidTuneRunning()) return;
  p = savedP;
  i = savedI;
  d = savedD;
  estimateIntegral();
  pidTuneState = PID_TUNE_FAILED;
  snprintf(pidTuneText, sizeof(pidTuneText), "PID: %s", why);
  Serial.printf("PID calibration: %s\n", why);
}

void pidTuneCancel(){
  pidTuneFail("cancelled");
  if(mokaStatus == 4) setMokaStatus(0);
}

int pidTunePhase(){
  return pidTuneState;
}

const char * pidTuneMessage(){
  return pidTuneText;
}

void setPidTuneOffset(double degrees){
    prefsLock(); MokaPreferences.begin("my-app", false);
    pidTuneOffset = clampPidTuneOffset(degrees);
    MokaPreferences.putFloat("pidTuneOffset", pidTuneOffset);
    MokaPreferences.end(); prefsUnlock();
}

double getPidTuneOffset(){
  return pidTuneOffset;
}

// After each PID window in status 4.
static void pidTuneStartStep(int step, uint32_t now){
  tuneStep = step;
  tuneSetpoint = tuneTargetTemp - (PID_TUNE_REFINE_STEPS - step) * PID_TUNE_REFINE_STEP;
  tuneStepStart = now;
  tuneStepMax = current;
  tuneCrossings = 0;
  tuneSide = 0;
  tuneStableSince = 0;
}

// Scales P (and D with it) and the integral after a refinement step.
static void pidTuneScale(double pFactor, double integralFactor){
  double newP = p * pFactor;
  if(newP > 2 * tuneBaseP) newP = 2 * tuneBaseP;
  double applied = newP / p;
  p = newP;
  d *= applied;
  i *= applied * integralFactor;
  estimateIntegral();
}

// After each PID window in status 4.
static void pidTuneStep(){
  uint32_t now = millis();
  if(now - tuneStartMs > PID_TUNE_TIMEOUT_MS){
    pidTuneFail("timed out");
    setMokaStatus(0);
    return;
  }
  if(pidTuneState == PID_TUNE_HEATING){
    target = tuneTargetTemp;
    if(tuneRiseMs == 0 && current >= tuneStartTemp + PID_TUNE_RISE_START) tuneRiseMs = now;
    if(tuneRiseMs == 0 || current < tuneStartTemp + PID_TUNE_RISE_END) return;
    double rate = (PID_TUNE_RISE_END - PID_TUNE_RISE_START) / ((now - tuneRiseMs) / 1000.0);
    double theta = (tuneRiseMs - tuneStartMs) / 1000.0 - PID_TUNE_RISE_START / rate;
    if(theta < 1) theta = 1;
    double kc = 1.0 / (2 * rate * theta);
    double newP = timeWindow * kc;
    double ki = newP / (8 * theta);
    float ambient = getAmbientTemp();
    double delta = tuneTargetTemp - (isnan(ambient) ? 25 : ambient);
    double newI = delta > 1 ? ki / delta : 0;
    double newD = newP * (theta / 2) * 1e6;
    Serial.printf("PID calibration: R %.3f C/s, dead time %.1f s -> P %.2f, I %.5f, D %.0f\n",
                  rate, theta, newP, newI, newD);
    if(!(newP >= 1 && newP <= 500 && newI > 0 && newI <= 1)){
      pidTuneFail("implausible result");
      setMokaStatus(0);
      return;
    }
    p = newP;
    i = newI;
    d = newD;
    tuneTheta = theta;
    tuneBaseP = newP;
    bestSettle = -1;
    pidTuneState = PID_TUNE_SETTLING;
    pidTuneStartStep(0, now);
    target = tuneSetpoint;
    estimateIntegral();
    snprintf(pidTuneText, sizeof(pidTuneText), "PID: P %.1f I %.4f, to %.1f C", p, i, tuneSetpoint);
    return;
  }
  if(pidTuneState != PID_TUNE_SETTLING) return;

  target = tuneSetpoint;
  if(current > tuneStepMax) tuneStepMax = current;
  // Setpoint crossings (0.05 C hysteresis) tell an oscillating step.
  double error = current - tuneSetpoint;
  int side = error > 0.05 ? 1 : (error < -0.05 ? -1 : tuneSide);
  if(tuneSide != 0 && side != tuneSide) tuneCrossings++;
  tuneSide = side;

  bool finalStep = tuneStep == PID_TUNE_REFINE_STEPS;
  uint32_t needed = finalStep ? PID_TUNE_STABLE_MS : PID_TUNE_STEP_STABLE_MS;
  bool tooLong = tuneStep > 0 && now - tuneStepStart > PID_TUNE_STEP_MAX_MS;
  if(fabs(error) > PID_TUNE_BAND){
    tuneStableSince = 0;
    snprintf(pidTuneText, sizeof(pidTuneText), "PID: step %d/%d to %.1f C (%+.1f)",
             tuneStep, PID_TUNE_REFINE_STEPS, tuneSetpoint, error);
    if(!tooLong) return;
  }
  else{
    if(tuneStableSince == 0) tuneStableSince = now;
    uint32_t stable = now - tuneStableSince;
    snprintf(pidTuneText, sizeof(pidTuneText), "PID: step %d/%d stable %lu/%lu s",
             tuneStep, PID_TUNE_REFINE_STEPS, stable / 1000, needed / 1000);
    if(stable < needed && !tooLong) return;
  }

  if(tuneStep > 0){
    // Evaluate the step.
    double overshoot = tuneStepMax - tuneSetpoint;
    double settle = (tooLong ? now : tuneStableSince) - tuneStepStart;
    settle /= 1000.0;
    Serial.printf("PID calibration: step %d with P %.2f I %.5f D %.0f: overshoot %.2f C, settled in %.0f s%s, %d crossings\n",
                  tuneStep, p, i, d, overshoot, settle, tooLong ? " (too long)" : "", tuneCrossings);
    if(overshoot <= PID_TUNE_MAX_OVERSHOOT && !tooLong && (bestSettle < 0 || settle < bestSettle)){
      bestSettle = settle;
      bestP = p;
      bestI = i;
      bestD = d;
    }
    if(finalStep){
      if(bestSettle >= 0){
        p = bestP;
        i = bestI;
        d = bestD;
      }
      setPID(p, i, d);   // saved
      pidTuneState = PID_TUNE_DONE;
      snprintf(pidTuneText, sizeof(pidTuneText), "PID saved: P %.1f I %.4f D %.0f", p, i, d);
      Serial.printf("PID calibration: done, %s\n", pidTuneText);
      setMokaStatus(0);
      return;
    }
    if(tuneCrossings >= 3 && d != 0){
      d = 0;
      Serial.println("PID calibration: step oscillated, D = 0");
    }
    if(overshoot > PID_TUNE_MAX_OVERSHOOT) pidTuneScale(0.75, 1 / 1.3);
    else if(tooLong || settle > 4 * tuneTheta) pidTuneScale(1.25, 1);
  }
  pidTuneStartStep(tuneStep + 1, now);
  target = tuneSetpoint;
}

// Defined with the other manual power functions below.
static void manualPowerUpdate();

void process(void *param){
 // TickType_t startTime = xTaskGetTickCount();
  TickType_t xLastWakeTime = xTaskGetTickCount();
const TickType_t xFrequency = pdMS_TO_TICKS(250);
BaseType_t xWasDelayed;
  // Safety net: this loop is what switches the heater off. If it ever stops
  // for the task watchdog's timeout (5 s), the board restarts, and the heater
  // is off from the first line of setup() (mokaHeaterOff).
  esp_task_wdt_add(NULL);
  while(true){
    esp_task_wdt_reset();
    checkTimeLimits();
    checkPreheatReady();
//vTaskDelay((150) / portTICK_PERIOD_MS);
    //updateCurrentPressure();
     if(current > MAX_SAFE_TEMP){
      // Over-temperature: heater off and moka OFF, in every mode.
      connected=false;
      heaterDuty = 0;
      heaterWrite(getrelayStatus(LOW));
      if(mokaStatus != 0){
        Serial.printf("Over-temperature (%.1f C > %.0f C): switching off\n", current, MAX_SAFE_TEMP);
        setMokaStatus(0);
      }
    }
    else if(current <= -127.0 || mokaStatus == 0){
      connected=false;
      heaterDuty = 0;
      heaterWrite(getrelayStatus(LOW));
      // Manual power has no temperature control: losing the sensor stops it
      // for good instead of resuming when the reading comes back.
      if(mokaStatus == 3) setMokaStatus(0);
    }
    else if(mokaStatus == 3){
      // Manual power: fixed duty cycle, no PID, until the boiling point
      // (at the current pressure) + manualCutoffAboveBoiling is reached.
      connected=true;
      if(current >= currentBoilingPoint() + manualCutoffAboveBoiling){
        heaterWrite(getrelayStatus(LOW));
        setMokaStatus(0);
        beepBrewEnd();
      }
      else{
        manualPowerUpdate();
      }
    }
    else{  
      connected=true;
        if(!running){
    pidUpdate();
    if(getMokaStatus() == 4) pidTuneStep();
    if(getMokaStatus() == 1 || getMokaStatus() == 2){
      trendAdd(current);
      double rate = 0, duty = 0;
      bool windowDone = waterEstimateStep(&rate, &duty);
      if(getMokaStatus() == 2) checkBrewEnd(windowDone, rate, duty);
    }
    if(getMokaStatus() == 2 && brewstart == false && (current) >= getCalibratedTemp()+ bloomOffset){
      brewstart = true;
      startTime = millis() - elapsedTime;
      //startTime = xTaskGetTickCount();
    }
    // Preheat target checked every cycle: its limit follows the boiling
    // point, which moves with the ambient pressure.
    if(getMokaStatus() == 1){
      double heatingTarget = calibrationHeating ? MAX_HEATING_TARGET : getTargetHeatingTemp();
      if(heatingTarget != target){
        target = heatingTarget;
        estimateIntegral();
      }
    }
    if(changePending){
      changePending = false;
      if(getMokaStatus() == 2){
        if(profileBrew){
          target = profileTarget;
        }
        else if(bloomfinished == false && bloomCurrentTargetTime > 0){
          target = getCalibratedTemp() + bloomOffset;
        }
        else{
          target = boil;
        }
        
      }
      estimateIntegral();
    }
  }

  }
    // Start the brew/bloom timer task once the brew begins; it deletes itself
    // as soon as the status leaves 2.
    if(getMokaStatus() == 2 && brewstart == true && brewTimerTask == NULL){
      // No I2C: runs on the UI core, away from the bus traffic.
      xTaskCreatePinnedToCore(brewTimer, "brewTimer", 2048, NULL, 4, &brewTimerTask, CORE_UI);
    }
    // Heater activation over this ~250 ms cycle, for getHeaterAverage().
    portENTER_CRITICAL(&heaterAverageLock);
    heaterDutySum += heaterDuty;
    heaterDutyCount++;
    portEXIT_CRITICAL(&heaterAverageLock);
xWasDelayed = xTaskDelayUntil( &xLastWakeTime, xFrequency );
    //vTaskDelay( pdMS_TO_TICKS( 30 ));
}

}

// Updates brew and bloom times every 100 ms while extracting. Created by
// process() when the brew starts; runs in its own task because process()
// blocks for a whole PID time window in pidUpdate(). Ends itself as soon as
// the moka status is no longer 2.
void brewTimer(void *param){
  double aux;
  TickType_t xLastWakeTime = xTaskGetTickCount();
  const TickType_t xFrequency = pdMS_TO_TICKS(100);
  while(getMokaStatus() == 2){
    aux = millis() - startTime + elapsedTime;

    if(bloomTime >= bloomCurrentTargetTime || bloomfinished == true){
      bloomfinished = true;
      // A profile brew sets its own target (the bloom is part of its curve).
      if(!profileBrew) target = boil;
    }
    else{bloomTime = aux/1000;}
    brewTime = aux/1000;
    xTaskDelayUntil( &xLastWakeTime, xFrequency );
  }
  brewTimerTask = NULL;
  vTaskDelete(NULL);
}

void setBloomTime(double overrideTime){
    prefsLock(); MokaPreferences.begin("my-app", false);
    bloomCurrentTargetTime = overrideTime;
    bloomDefaultTargetTime= overrideTime;
    MokaPreferences.putFloat("bloomTime", bloomDefaultTargetTime);
    MokaPreferences.end(); prefsUnlock();
}
void setManualBloomTime(double overrideTime){
    bloomCurrentTargetTime = overrideTime;
}
void skipBloom(){
  if(brewstart == true){
    bloomCurrentTargetTime = bloomDefaultTargetTime;
    bloomfinished = true;
  }
    
}
void setManualCutoff(int degreesAboveBoiling){
    prefsLock(); MokaPreferences.begin("my-app", false);
    manualCutoffAboveBoiling = clampManualCutoff(degreesAboveBoiling);
    MokaPreferences.putInt("cutoffAbove", manualCutoffAboveBoiling);
    MokaPreferences.end(); prefsUnlock();
}

int getManualCutoff(){
  return manualCutoffAboveBoiling;
}

void setPreheatOffset(double degrees){
    prefsLock(); MokaPreferences.begin("my-app", false);
    preheatOffset = clampPreheatOffset(degrees);
    MokaPreferences.putFloat("preheatOffset", preheatOffset);
    MokaPreferences.end(); prefsUnlock();
}

double getPreheatOffset(){
  return preheatOffset;
}

void setOvershootMargin(double degrees){
    prefsLock(); MokaPreferences.begin("my-app", false);
    overshootMargin = clampOvershootMargin(degrees);
    MokaPreferences.putFloat("overshoot", overshootMargin);
    MokaPreferences.end(); prefsUnlock();
}

double getOvershootMargin(){
  return overshootMargin;
}

void setOvershootSeconds(double seconds){
    prefsLock(); MokaPreferences.begin("my-app", false);
    overshootSeconds = clampOvershootSeconds(seconds);
    MokaPreferences.putFloat("overshootSec", overshootSeconds);
    MokaPreferences.end(); prefsUnlock();
}

double getOvershootSeconds(){
  return overshootSeconds;
}

void setPreheatLimit(double minutes){
    prefsLock(); MokaPreferences.begin("my-app", false);
    preheatLimitMinutes = clampTimeLimit(minutes);
    MokaPreferences.putFloat("preheatLimit", preheatLimitMinutes);
    MokaPreferences.end(); prefsUnlock();
}

double getPreheatLimit(){
  return preheatLimitMinutes;
}

void setBrewLimit(double minutes){
    prefsLock(); MokaPreferences.begin("my-app", false);
    brewLimitMinutes = clampTimeLimit(minutes);
    MokaPreferences.putFloat("brewLimit", brewLimitMinutes);
    MokaPreferences.end(); prefsUnlock();
}

double getBrewLimit(){
  return brewLimitMinutes;
}

void setBrewLimitAsk(bool on){
    prefsLock(); MokaPreferences.begin("my-app", false);
    brewLimitAsk = on;
    MokaPreferences.putBool("brewLimitAsk", on);
    MokaPreferences.end(); prefsUnlock();
}

bool getBrewLimitAsk(){
  return brewLimitAsk;
}

void setBrewLimitExtend(double seconds){
    if(isnan(seconds)) return;
    if(seconds < TIME_LIMIT_EXTEND_MIN) seconds = TIME_LIMIT_EXTEND_MIN;
    if(seconds > TIME_LIMIT_EXTEND_MAX) seconds = TIME_LIMIT_EXTEND_MAX;
    prefsLock(); MokaPreferences.begin("my-app", false);
    brewLimitExtendSeconds = seconds;
    MokaPreferences.putFloat("brewLimitExtS", seconds);
    MokaPreferences.end(); prefsUnlock();
}

double getBrewLimitExtend(){
  return brewLimitExtendSeconds;
}

bool getManualTakeover(){
  return manualTakeover && mokaStatus == 2;
}

int getTimeLimitQuestion(){
  uint32_t since = limitAskSinceMs;
  if(since == 0 || mokaStatus != 2) return 0;
  uint32_t waited = millis() - since;
  if(waited >= TIME_LIMIT_ANSWER_MS) return 1;
  return (TIME_LIMIT_ANSWER_MS - waited + 999) / 1000;
}

bool answerTimeLimit(int answer){
  if(limitAskSinceMs == 0 || answer < TIME_LIMIT_EXTEND || answer > TIME_LIMIT_MANUAL) return false;
  limitAnswer = answer;
  return true;
}

int getBrewStopReason(){
  return brewStopReason;
}

float getHeaterDuty(){
  return heaterDuty;
}

float getHeaterAverage(){
  portENTER_CRITICAL(&heaterAverageLock);
  float average = heaterDutyCount ? heaterDutySum / heaterDutyCount : heaterDuty;
  heaterDutySum = 0;
  heaterDutyCount = 0;
  portEXIT_CRITICAL(&heaterAverageLock);
  return average;
}

float getWaterGainRatio(){
  return waterGainRatio;
}

void setLowWaterRatio(double ratio){
    prefsLock(); MokaPreferences.begin("my-app", false);
    lowWaterRatio = clampLowWaterRatio(ratio);
    MokaPreferences.putFloat("lowWaterRatio", lowWaterRatio);
    MokaPreferences.end(); prefsUnlock();
}

double getLowWaterRatio(){
  return lowWaterRatio;
}

void setLowWaterHold(double seconds){
    prefsLock(); MokaPreferences.begin("my-app", false);
    lowWaterHoldSeconds = clampLowWaterHold(seconds);
    MokaPreferences.putFloat("lowWaterHold", lowWaterHoldSeconds);
    MokaPreferences.end(); prefsUnlock();
}

double getLowWaterHold(){
  return lowWaterHoldSeconds;
}

void setLowWaterBelow(double degrees){
    prefsLock(); MokaPreferences.begin("my-app", false);
    lowWaterBelow = clampLowWaterBelow(degrees);
    MokaPreferences.putFloat("lowWaterBelow", lowWaterBelow);
    MokaPreferences.end(); prefsUnlock();
}

double getLowWaterBelow(){
  return lowWaterBelow;
}

void setOvershootStop(bool on){
    prefsLock(); MokaPreferences.begin("my-app", false);
    overshootStopOn = on;
    MokaPreferences.putBool("overshootStop", on);
    MokaPreferences.end(); prefsUnlock();
}

bool getOvershootStop(){
  return overshootStopOn;
}

void setLowWaterStop(bool on){
    prefsLock(); MokaPreferences.begin("my-app", false);
    lowWaterStopOn = on;
    MokaPreferences.putBool("lowWaterStop", on);
    MokaPreferences.end(); prefsUnlock();
}

bool getLowWaterStop(){
  return lowWaterStopOn;
}

void setHeaterPower(double percent){
    prefsLock(); MokaPreferences.begin("my-app", false);
    heaterPower = clampHeaterPower(percent);
    MokaPreferences.putFloat("heaterPower", heaterPower);
    MokaPreferences.end(); prefsUnlock();
}

double getHeaterPower(){
  return heaterPower;
}

// Heater power in use now: the replayed profile's, or the setting's.
double getActiveHeaterPower(){
  double profile = profileHeaterPower;
  return (profileBrew && profile > 0) ? profile : heaterPower;
}

// Share of the PID's output the heater delivers now (see heaterPower).
static double heaterScale(){
  return (mokaStatus == 1 || mokaStatus == 2) ? getActiveHeaterPower() / 100.0 : 1.0;
}

void calibrationHeatingOn(){
  setMokaStatus(1);
  calibrationHeating = true;
}

void calibrationHeatingOff(){
  calibrationHeating = false;
  // The preheat that follows gets its whole time limit.
  statusSinceMs = millis();
}

bool isCalibrationHeating(){
  return calibrationHeating;
}

void setBloomOffset(double overrideTemp){
    prefsLock(); MokaPreferences.begin("my-app", false);
    bloomOffset = overrideTemp;
    MokaPreferences.putFloat("bloomOffset", bloomOffset);
    MokaPreferences.end(); prefsUnlock();
}

double getBloomTargetTime(){

  return bloomCurrentTargetTime;
}

int getBrewPhase(){
  if(!brewstart) return BREW_PHASE_HEATING;
  if(!bloomfinished && bloomCurrentTargetTime > 0) return BREW_PHASE_BLOOM;
  return BREW_PHASE_EXTRACTING;
}

double getBloomTime(){
  if(bloomCurrentTargetTime > 0 ){
    return bloomTime;
  }
  else return -1;
}

double getBloomOffset(){
  return bloomOffset;
}

double getBrewTime(){
  return brewTime;
}

// Manual power mode (status 3): no PID, the relay is on for
// manualPowerPercent of every time window.
static volatile int manualPowerPercent = 100;

void setManualPower(int percent){
  if(percent < 0) percent = 0;
  if(percent > 100) percent = 100;
  manualPowerPercent = percent;
}

int getManualPower(){
  return manualPowerPercent;
}

// True when the temperature reading is valid (not disconnected / -127).
static bool temperatureValid(){
  return !isnan(current) && current > -127.0;
}

// Refuses to start without a valid temperature reading.
void manualPowerOn(int percent){
  if(!temperatureValid()) return;
  setManualPower(percent);
  setMokaStatus(3);
}

void setProfileTarget(float temp){
  profileTarget = temp > MAX_BOILING_TARGET ? MAX_BOILING_TARGET : temp;
  changePending = true;
}

// Refuses to start without a valid temperature reading. setMokaStatus()
// clears profileBrew, so it is set after the status.
void profileBrewOn(float firstTarget, int heaterPercent){
  if(!temperatureValid()) return;
  setMokaStatus(2);
  // No bloom phase of its own: the saved curve already holds it.
  bloomCurrentTargetTime = 0;
  // The heater power it was brewed with (0: not recorded, older profiles).
  profileHeaterPower = heaterPercent > 0 ? clampHeaterPower(heaterPercent) : 0;
  setProfileTarget(firstTarget);
  profileBrew = true;
}

// One time window in manual mode: heater on for manualPowerPercent of it.
static void manualPowerUpdate(){
  running = true;
  heaterDuty = manualPowerPercent / 100.0;
  double onTime = timeWindow * manualPowerPercent / 100.0;
  if(onTime > 0){
    heaterWrite(getrelayStatus(HIGH));
    vTaskDelay( pdMS_TO_TICKS( onTime ));
  }
  heaterWrite(getrelayStatus(LOW));
  if(timeWindow - onTime > 0){
    vTaskDelay( pdMS_TO_TICKS( timeWindow - onTime ));
  }
  running = false;
}

 void pidUpdate(){
   running = true;
   double trendRate = NAN, trendAccel = NAN;
   double lead = 0;
   if(trendFit(&trendRate, &trendAccel) && trendRate > 0){
     lead = PID_LEAD_SECONDS * trendRate;
     if(lead > PID_LEAD_MAX) lead = PID_LEAD_MAX;
   }
   temperature = current + lead;
   // The first step after a pause (the moka was OFF) does not count for the
   // integral: AutoPID would add error x the whole pause to it.
   static uint32_t lastRunMs = 0;
   uint32_t now = millis();
   bool resumed = now - lastRunMs > PID_RESUME_MS;
   lastRunMs = now;
   // Target the PID was preset for, and whether the integral is held at the
   // preset during the climb (see INTEGRAL_HOLD_PREHEAT / _EXTRACT).
   static double presetTarget = NAN;
   static bool integralPaused = false;
   if(pidClearPending || isnan(presetTarget) || fabs(target - presetTarget) >= TARGET_CHANGE_RESET){
     pidClearPending = false;
     pidPreset();
     presetTarget = target;
     // Held until near the target when climbing to it; above it the heater
     // is off and the integral frozen anyway.
     integralPaused = target - current > INTEGRAL_PAUSE_END;
   }
   if(target - current <= INTEGRAL_PAUSE_END) integralPaused = false;
   double integralBefore = myPID.getIntegral();
   myPID.run();
   if(resumed || integralPaused) myPID.setIntegral(integralBefore);
   // Serial log, once a second while the PID runs, to tune the gains from
   // recorded runs: time (ms), status, temperature, target, output (fraction
   // of the window), the P and I shares of the output (ms of the window), room
   // temperature, the P, I, D settings, 1 while the integral is paused, and
   // the temperature's speed (C/s) and acceleration (C/s^2) (see trendFit;
   // nan until it has samples) and the lead the PID saw (C, PID_LEAD_SECONDS).
   // For the debug page (getPidState): shares of the output, % of the window.
   pidLastP = 100.0 * p * (target - temperature) / timeWindow;
   pidLastI = 100.0 * scheduledKi * myPID.getIntegral() / timeWindow;
   pidLastPaused = integralPaused;
   static uint8_t logDivider = 0;
   if(++logDivider >= 4){
     logDivider = 0;
     brewLogf("PIDLOG,%lu,%d,%.2f,%.2f,%.3f,%.1f,%.1f,%.1f,%.3f,%.6f,%.3f,%d,%.3f,%.4f,%.2f\n",
                   (unsigned long)now, mokaStatus, current, target, pidValue / timeWindow,
                   p * (target - temperature), scheduledKi * myPID.getIntegral(),
                   (double)getAmbientTemp(), p, i, d, integralPaused ? 1 : 0, trendRate, trendAccel, lead);
   }
   // Heater on-time in this window: the PID's output, reduced while
   // extracting by the extraction power setting (heaterScale()).
   double onTime = pidValue * gain * heaterScale();
   if(onTime < 0) onTime = 0;
   if(onTime > timeWindow) onTime = timeWindow;
   heaterDuty = onTime / timeWindow;
    //if(pidValue>0){
     heaterWrite(getrelayStatus(HIGH));
     vTaskDelay( pdMS_TO_TICKS( onTime ));//}
     //if(pidValue<timeWindow){
      heaterWrite(getrelayStatus(LOW));
      vTaskDelay( pdMS_TO_TICKS( timeWindow - onTime ));//}
   running = false;
 }

// Consecutive failed NTC readings after which the sensor is treated as
// disconnected (-127), which turns the heater off in process().
#define NTC_MAX_FAILED_READS 5
static int failedNtcReads = 0;

// A reading this far (C) from the current temperature is a sudden change:
// it is read again and only accepted if the new reading confirms it.
#define NTC_JUMP_CONFIRM 3.0

#define NTC_READ_OK           0
#define NTC_READ_FAILED       1   // I2C error, keep the previous temperature
#define NTC_READ_DISCONNECTED 2   // divider open or shorted

// One NTC reading: temperature (C) and the raw ADC value it came from.
static int readNtc(double *tempOut, double *ntcReadOut){
  // Read both channels first; if either failed (NAN), no temperature is
  // computed from bad data.
  // Outlier margins in volts (25 and 100 counts of the +-6.144 V range).
  double refRead = averageADSRead(ADS_REF_CHANNEL, 5, ADS_REF_MARGIN_V, refVoltage);
  double ntcRead = averageADSRead(ADS_NTC_CHANNEL, 8, ADS_NTC_MARGIN_V, ntcValue);
  if(isnan(refRead) || isnan(ntcRead)) return NTC_READ_FAILED;
  // Counts to volts at the current gain (see selectAdsGain()).
  refVoltage = ads.toVoltage(1)*refRead;

double resistance;
 double kelvin;
 double vm = 0.0;
 double aux = 0;
vm = ads.toVoltage(1)*ntcRead;
  // NTC divider open or shorted (0 V or at the reference): no temperature can
  // be computed.
  if(vm <= 0 || vm >= refVoltage) return NTC_READ_DISCONNECTED;
resistance = (refVoltage - vm)*(resistorFixed/vm);
aux = shA + (shB * log(resistance)) + (shC * pow(log(resistance), 3));
kelvin =1.0/aux;
  *tempOut = kelvin - 273.15;
  *ntcReadOut = ntcRead;
  return NTC_READ_OK;
}

void updateTempNTC(){
  double rawTemp, ntcRead;
  int result = readNtc(&rawTemp, &ntcRead);
  if(result == NTC_READ_FAILED){
    if(++failedNtcReads >= NTC_MAX_FAILED_READS){
      current = -127.0f;
    }
    return;
  }
  failedNtcReads = 0;
  if(result == NTC_READ_DISCONNECTED){
    // Reported right away instead of NAN. ntcValue is reset so the outlier
    // filter does not compare against this reading.
    ntcValue = 0;
    current = -127.0f;
    return;
  }
  // Sudden change from a valid temperature: read again and accept it only if
  // the second reading agrees with the first; otherwise it was a glitch and
  // the current temperature is kept (the next cycle reads again).
  if(current > 0 && fabs(rawTemp - current) > NTC_JUMP_CONFIRM){
    double confirmTemp, confirmRead;
    if(readNtc(&confirmTemp, &confirmRead) != NTC_READ_OK ||
       fabs(confirmTemp - rawTemp) > NTC_JUMP_CONFIRM){
      brewLogf("Temperature jump not confirmed: %.1f -> %.1f C, kept %.1f C\n",
                    current, rawTemp, current);
      return;
    }
    rawTemp = confirmTemp;
    ntcRead = confirmRead;
  }
  ntcValue = ads.toVoltage(1)*ntcRead;
  // Low-pass filter against the previous valid reading (current): changes
  // under 2 C are blended 75/25 to reduce noise, larger (confirmed) jumps pass
  // straight through. Without a valid previous reading (start-up, after a
  // disconnect) the raw value is used.
  double temp = rawTemp;
  if(current > 0 && fabs(rawTemp - current) < 2){
    temp = (rawTemp * 0.75) + (current * 0.25);
  }

  Serial.println(temp);
  if(temp>0){
      current=(temp);
  }
  else{current = -127.0f; }

}

float getCurrentTemp(){
    return current;
  }

int getMokaStatus(){
  return mokaStatus;
}
//0 OFF, 1 HEAT, 2 BOIL
void setMokaStatus(int status){
  changePending = true;
  // A brew starts with a clean PID (see pidClearPending).
  if(mokaStatus == 0 && status != 0) pidClearPending = true;
  mokaStatus = status;
  statusSinceMs = millis();   // time limits count from here (PREHEAT / EXTRACT)
  limitAskSinceMs = 0;        // any status change answers the time-limit question
  limitAnswer = 0;
  limitExtraMs = 0;
  manualTakeover = false;
  // Any status change ends a profile brew or a calibration (profileBrewOn
  // and calibrationHeatingOn set them again).
  profileBrew = false;
  calibrationHeating = false;
  targetReached = false;
  seenBelowTarget = false;
  reachedTarget = NAN;
  brewStopReason = BREW_STOP_NONE;
  // Leaving the PID calibration any other way cancels it (OFF, another mode,
  // over-temperature); a new brew clears its last result.
  if(status != 4) pidTuneFail("cancelled");
  if(status != 0 && status != 4 && !pidTuneRunning()) pidTuneState = PID_TUNE_IDLE;
  if(status == 2) waterExtractionStart();
  else waterReset();
  if(status == 1 || status == 0 || status == 3){
    brewstart = false;
    bloomfinished = false;
    bloomTime = 0;
    brewTime = 0;
    // A manual bloom (long press EXTRACT: 300 s) only applies to that brew;
    // the next one uses the saved bloom time again.
    bloomCurrentTargetTime = bloomDefaultTargetTime;
  }
}
void brewMokaManual(double time){
  bloomCurrentTargetTime = time;
  setMokaStatus(2);
}
// Setpoint the PID is currently driving to (bloom or boiling target while
// extracting, heating target while preheating).
float getPidTarget(){
  return target;
}

bool getPidState(float *pPercent, float *iPercent, bool *integralPaused){
  *pPercent = pidLastP;
  *iPercent = pidLastI;
  *integralPaused = pidLastPaused;
  // The PID drives the heater while preheating, extracting and calibrating.
  return mokaStatus == 1 || mokaStatus == 2 || mokaStatus == 4;
}

float getTargetBoilingTemp(){
    return boil;
  }
// Limited to getHeatingLimit() when read, as the limit moves with the
// pressure (the saved value is kept).
float getTargetHeatingTemp(){
    float limit = getHeatingLimit();
    return heat < limit ? heat : limit;
  }
void setTargetBoilingTemp(float temp){
  boil = temp > MAX_BOILING_TARGET ? MAX_BOILING_TARGET : temp;
  changePending = true;
  }
// Whole degrees (floored): a profile's preheat temperature is a recorded
// reading such as 93.4 C.
void setTargetHeatingTemp(float temp){
  temp = floorf(temp);
  heat = temp > MAX_HEATING_TARGET ? MAX_HEATING_TARGET : temp;
  changePending = true;
  }

void getPID(double *pid){
  pid[0] = p; pid[1] = i; pid[2] = d;
}

void getResistorValues(double *data){
  //double aux[3];
  data[0] = resistorFixed;
  //data[1] = ntcRefResistor;
  //data[2] = ntcBeta;
  data[1] = shA;
  data[2] = shB;
  data[3] = shC;
  //return aux;
}

void setPID(double newP, double newI, double newD){
  prefsLock(); MokaPreferences.begin("my-app", false);
  p = newP; i = newI; d = newD;
  savePid(newP, newI, newD);
  // i is the per-degree factor: re-apply the scheduled Ki (saving any
  // setting mid-brew must not replace it with the raw factor).
  estimateIntegral();
  MokaPreferences.end(); prefsUnlock(); 
}
// Back to the firmware's default P, I and D: the stored ones are removed, so
// a later firmware with other defaults applies them too.
void resetPidDefaults(){
  prefsLock(); MokaPreferences.begin("my-app", false);
  MokaPreferences.remove("savedP");
  MokaPreferences.remove("kiPerDegree");
  MokaPreferences.remove("savedD");
  p = defaultp; i = defaulti; d = defaultd;
  estimateIntegral();
  MokaPreferences.end(); prefsUnlock();
}

void getDefaultPID(double *pid){
  pid[0] = defaultp; pid[1] = defaulti; pid[2] = defaultd;
}

void setResistorValues(double newR, double newA, double newB, double newC){
  prefsLock(); MokaPreferences.begin("my-app", false);
  // Applied right away (not only saved), so the temperature reading and the
  // settings page use the new values without a reboot.
  resistorFixed = newR;
  shA = newA; shB = newB; shC = newC;
  saveResistorValues(newR, newA, newB, newC);
  MokaPreferences.end(); prefsUnlock(); 
}

// Schedules Ki with the heat loss, which grows with the difference between
// the target and the room: Ki = i (the "I" setting, per degree) * delta.
// Called on every target change and when the PID settings are saved.
void estimateIntegral(){
  estimateIntegralFor(target);
}

static void estimateIntegralFor(double forTarget){
  double delta = forTarget - pidAmbient();
  if(delta < 0) delta = 0;
  scheduledKi = i * delta;
  myPID.setGains(p, scheduledKi, d);
}
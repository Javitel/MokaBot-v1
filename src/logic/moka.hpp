#ifdef __cplusplus
extern "C" {
#endif


// Heater pin, ADS1115 and saved settings; once from setup(), after the
// sensor bus is up. Not named init(): with C linkage that replaced the
// Arduino core's own init() hook, which runs it before setup(), before any
// bus or the serial port exists.
void mokaInit(void);
// The heater pin(s) as outputs, switched off. First thing in setup(): until
// then they float, and a floating relay / SSR input can switch the heater on.
void mokaHeaterOff(void);
void pidUpdate(void);
void updateSensors(void *param);
// Task: reads the ambient pressure and temperature (BMP280) periodically.
void getAmbientData(void *param);
void process(void *param);
void brewTimer(void *param);   
void updateTemp(void);
void updateTempNTC(void);
void averageTemp();
float getCurrentTemp();
int getMokaStatus();
//0 OFF, 1 HEAT, 2 BOIL, 3 MANUAL POWER, 4 PID CALIBRATION
void setMokaStatus(int status);
// Manual power mode: relay on for `percent` (0-100) of each PID time window,
// without the PID. manualPowerOn() also switches to status 3.
void manualPowerOn(int percent);
void setManualPower(int percent);
int getManualPower();
// Degrees above the boiling point at which manual power switches off
// (negative = below). Saved in Preferences.
void setManualCutoff(int degreesAboveBoiling);
int getManualCutoff();
// Preheat is limited to the boiling point + this offset (-10..0 C, default
// -2). Saved in Preferences.
void setPreheatOffset(double degrees);
double getPreheatOffset();
// An extraction (normal or profile) ends when, after reaching its target, the temperature
// goes this far above it (water running low). 0.7..10 C, default 0.7, and only while still climbing fast. Saved in
// Preferences.
void setOvershootMargin(double degrees);
double getOvershootMargin();
// Overshoot window (s): the brew ends when the temperature was above the
// overshoot margin for more than half of the last this many seconds; 0-60,
// 0 = at once. Saved.
void setOvershootSeconds(double seconds);
double getOvershootSeconds();
// Why the last extraction (normal or profile) ended by itself, until the next
// status change: BREW_STOP_NONE, BREW_STOP_OVERSHOOT (above target + overshoot
// margin) or BREW_STOP_LOW_WATER (boiler heating much faster than at the
// start, see the low water detection in moka.cpp).
#define BREW_STOP_NONE      0
#define BREW_STOP_OVERSHOOT 1
#define BREW_STOP_LOW_WATER 2
#define BREW_STOP_PREHEAT_TIME 3   // preheat ran for its time limit
#define BREW_STOP_BREW_TIME    4   // extraction ran for its time limit
int getBrewStopReason();
// Time limits (minutes, 0 = none, otherwise 1-60): the moka switches OFF when
// a preheat or an extraction has run this long, counted from PREHEAT /
// EXTRACT. Not for profile replays (they end at their saved length), the
// boiling calibration, the PID calibration or manual power. Saved.
void setPreheatLimit(double minutes);
double getPreheatLimit();
void setBrewLimit(double minutes);
double getBrewLimit();
// At the extraction time limit, ask on the screen and the brew page first
// (on by default): +N s (the extension, 10-600 s, 30 by default, then it asks
// again), manual (no time limit or automatic stops for the rest of this
// brew) or stop; no answer in 10 s stops.
void setBrewLimitAsk(bool on);
bool getBrewLimitAsk();
void setBrewLimitExtend(double seconds);
double getBrewLimitExtend();
// The time-limit question: seconds left to answer (1-10), 0 when not asked.
int getTimeLimitQuestion();
#define TIME_LIMIT_EXTEND 1
#define TIME_LIMIT_STOP   2
#define TIME_LIMIT_MANUAL 3
// The answer (TIME_LIMIT_*); false when nothing is being asked.
bool answerTimeLimit(int answer);
// The extraction was switched to manual at the time limit.
bool getManualTakeover();
// Preheating and at its target: true once the temperature reaches the target,
// kept down to 0.4 C below it (the screen's READY, the filled EXTRACT button).
bool isPreheatReady();

// PID calibration (status 4): from water at most 10 C above the room, full
// power; the heating rate and dead time give P, I and D, refined over three
// 1.5 C steps up to boiling point + offset (less overshoot, faster settling);
// the best ones are saved once the target holds within +-0.4 C for 60 s.
#define PID_TUNE_IDLE     0
#define PID_TUNE_HEATING  1   // full power, measuring
#define PID_TUNE_SETTLING 2   // new gains holding the target
#define PID_TUNE_DONE     3   // saved
#define PID_TUNE_FAILED   4   // cancelled / timed out / implausible: old gains kept
// Start condition: OFF, valid reading, water at most 10 C above the room.
bool pidTuneReady();
bool pidTuneStart();
void pidTuneCancel();
int pidTunePhase();
const char * pidTuneMessage();
float pidTuneTarget();
// Calibration target = boiling point + this (-15..0, default -5). Saved.
void setPidTuneOffset(double degrees);
double getPidTuneOffset();
// Heater on-time fraction (0..1) of the last PID / manual power window.
float getHeaterDuty();
// Average heater activation (0-1) since the last call: every on-time of the
// 250 ms windows in between counts, short pulses included (the debug page).
float getHeaterAverage();
// Heating gain now / at the start of the extraction (1 = as full; higher =
// less water); NAN until known.
float getWaterGainRatio();
// Gain ratio that ends an extraction (1.2..5, 0 = off, the default). Saved
// in Preferences.
void setLowWaterRatio(double ratio);
double getLowWaterRatio();
// Low water stops wait until the target has been held this long (0-600 s).
void setLowWaterHold(double seconds);
double getLowWaterHold();
// "Can't hold the target": at least this far below it (0.5-10 C).
void setLowWaterBelow(double degrees);
double getLowWaterBelow();
// The end conditions on or off (saved). Off, they only log what they would
// have done. Overshoot is on by default; low water too when an older
// version had a low water ratio set.
void setOvershootStop(bool on);
bool getOvershootStop();
void setLowWaterStop(bool on);
bool getLowWaterStop();
// Heater power while preheating and extracting, 10-100 % of the full
// heater (saved). A replayed profile uses the power saved with it.
void setHeaterPower(double percent);
double getHeaterPower();
// The power in use now (the replayed profile's or the setting's), %.
double getActiveHeaterPower();
// Highest preheat target: boiling point (current pressure) + preheat offset,
// at most 110 C.
float getHeatingLimit();
// Boiling point (C) at the ambient pressure now (the calibrated one without
// a pressure reading).
float getBoilingPointNow();
// Boiling calibration: preheat (status 1) towards 110 C, past the preheat
// limit. Any status change ends it.
void calibrationHeatingOn();
void calibrationHeatingOff();
bool isCalibrationHeating();
void brewMokaManual(double time);
// Extraction driven by a saved profile: the PID follows the target given with
// setProfileTarget() (no bloom/boiling targets) until the status changes.
// Refuses to start without a valid temperature reading.
void profileBrewOn(float firstTarget, int heaterPercent);
void setProfileTarget(float temp);
void setBloomTime(double overrideTime);
void setBloomOffset(double overrideTime);
// Setpoint the PID is currently driving to.
float getPidTarget();
// The last PID step: its P and I shares of the heater output (% of the
// window; their sum, limited to 0-100, is the output) and whether the
// integral is held at its preset. False when the PID is not driving the
// heater (OFF, manual power): the values are then stale.
bool getPidState(float *pPercent, float *iPercent, bool *integralPaused);
float getTargetBoilingTemp();
float getTargetHeatingTemp();
void setTargetBoilingTemp(float temp);
void setTargetHeatingTemp(float temp);
void getPID(double *pid);
// Fills data[0..5]: fixed R, NTC R, NTC beta, Steinhart-Hart A, B, C.
void getResistorValues(double *data);
double readPid();
void setPID(double newP, double newI, double newD);
// Removes the stored P, I and D: the firmware's defaults apply (now and after
// updates that change them).
void resetPidDefaults();
void getDefaultPID(double *pid);
void setResistorValues(double newR, double newA, double newB, double newC);
// Extraction (status 2): heating to the bloom temperature, bloom, then
// extraction.
#define BREW_PHASE_HEATING    0
#define BREW_PHASE_BLOOM      1
#define BREW_PHASE_EXTRACTING 2
int getBrewPhase();
double getBloomTime();
double getBrewTime();
double getBloomOffset();
double getBloomTargetTime();
void setManualBloomTime(double overrideTime);
void skipBloom();
void estimateIntegral();
   #ifdef __cplusplus
      } // extern "C"
   #endif
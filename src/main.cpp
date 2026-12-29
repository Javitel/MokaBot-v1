//*********************************************************************************************************/
//  WT32-SC01-PLUS template for platform.io
//  created by Frits Jan / productbakery on 11 oktober 2022
//
//
// When working with the squareline editor from lvgl, set the project in squareline to:
// - Arduino, with TFT_eSPI (which we cannot use, but will replace with LovyanGFX in this main.cpp file)
// - 480 x 320, 16 bit display
// 
// Export the template project AND export the UI Files
// You will get a project directory with two directories inside, 'ui' and 'libraries'
// From the libraries directory, copy the lv_conf.h to this projects /src/ directory (overwrite the old one)
// From the ui directory, copy all files to this projects src/ui/ directory (you can empty the ui directory first if needed)
// The ui.ino file can/should be deleted because this main.cpp files takes over.
//
//*********************************************************************************************************/

#include <Arduino.h>
#include "sdkconfig.h"
#include "logic/moka.hpp"
#include "logic/sdBrowser.hpp"
#include "logic/pressureSensor.hpp"
#include "logic/webserver.hpp"
#include "logic/brewHistory.hpp"
#include "logic/brewLog.hpp"
#include "logic/bleLink.hpp"
#include "logic/api.hpp"
#include "taskCores.hpp"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"


#define USE_DYNAMIC_PARAMETERS      false
bool LOAD_DEFAULT_CONFIG_DATA = true;

#include <lvgl.h>
#include "ui/ui.h" // this is the ui generated with lvgl / squareline editor
// Display/touch driver: the board's, selected with a BOARD_* build flag in
// platformio.ini.
#include "devices/display.hpp"
#include "devices/beep.hpp"

#if defined(BOARD_WT32_SC01)
#include <esp_heap_caps.h>
#include <mbedtls/platform.h>
// TLS (the HTTPS update check and download, the HTTPS pages) needs about
// 40 KB in blocks of 16 KB. The WT32-SC01's internal RAM has less than that
// left once WiFi is on ("SSL - Memory allocation failed": the update check
// said "no version file"), so mbedTLS allocates from the 4 MB of PSRAM
// first, and from internal RAM only when that fails.
// Crypto contexts stay in internal RAM, where the hardware AES / SHA / bignum
// units work reliably (with everything in PSRAM, GitHub ended the handshake
// with a fatal alert). The 16 KB record buffers also go to internal RAM while
// there is a free block for them and TLS_INTERNAL_RESERVE is left over for
// WiFi and the other tasks, and to PSRAM otherwise. mbedTLS allocates the incoming buffer first,
// so it is the one that gets internal RAM: in PSRAM, received data was
// corrupted during the firmware download ("message MAC failed", the update
// stalled).
#define TLS_PSRAM_MIN_BYTES   4096
#define TLS_INTERNAL_RESERVE  8192
static void *tlsCalloc(size_t count, size_t size){
  size_t bytes = count * size;
  const uint32_t internal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  if(bytes < TLS_PSRAM_MIN_BYTES) return heap_caps_calloc(count, size, internal);
  if(heap_caps_get_largest_free_block(internal) >= bytes &&
     heap_caps_get_free_size(internal) >= bytes + TLS_INTERNAL_RESERVE){
    void *block = heap_caps_calloc(count, size, internal);
    if(block) return block;
  }
  return heap_caps_calloc_prefer(count, size, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, internal);
}
#endif

//************************************************************************************
//  SETUP AND LOOP
//*********************************************************

int frame = 0;
float currentPressure;
float currentTemp;
float aux;
bool initCycle = true;
String text;

TaskHandle_t PIDTask = NULL; 
TaskHandle_t UITask = NULL;  
TaskHandle_t WebserviceTask = NULL;  
TaskHandle_t SensorTask = NULL;  
TaskHandle_t LabelsTasks = NULL;  
TaskHandle_t AmbientDataTask = NULL; 

String prepareLabel(float value, int precision, String label){
  return String(value, precision)+label;
}

String htmlTemp() {
    return String(currentTemp);
}

// LVGL is not thread safe: the UI task and the labels task share this lock.
// Not static: the Game Boy easter egg (src/games/gameboy.cpp) takes it to
// stop LVGL drawing while it owns the screen.
SemaphoreHandle_t lvglMutex;

void refreshUI(void *param){
  /*Initialize the input device driver*/
  TickType_t xLastWakeTime;
  const TickType_t xFrequency = pdMS_TO_TICKS(20);
  BaseType_t xWasDelayed;
  xLastWakeTime = xTaskGetTickCount ();
  while(true){
    xSemaphoreTake(lvglMutex, portMAX_DELAY);
    lv_timer_handler();
    xSemaphoreGive(lvglMutex);
    xWasDelayed = xTaskDelayUntil( &xLastWakeTime, xFrequency );
  }
}

// Calls setter only when the text differs from the last one applied, so
// unchanged labels are not invalidated (and redrawn) on every refresh.
static void updateLabel(String &last,const String &text, void (*setter)(const char *)){
  if( !initCycle && text == last){ return;}
  last = text;
  setter(text.c_str());
}

// A target in the screen's unit without the unit letter, with decimals as
// set (Brew tab, Numbers): "96.0°" / "96°".
static String targetValue(float celsius){
  float value = ui_use_fahrenheit() ? celsius * 9 / 5 + 32 : celsius;
  if(ui_show_decimals()) return String(value, 1) + "\xC2\xB0";
  return String((int)lroundf(value)) + "\xC2\xB0";
}

// Whole degrees in the screen's unit, e.g. "96°" ("--" when unknown).
static String wholeDegrees(float celsius){
  if(isnan(celsius)) return "--";
  float value = ui_use_fahrenheit() ? celsius * 9 / 5 + 32 : celsius;
  return String((int)lroundf(value)) + "\xC2\xB0";
}

String formatValue(float value, const char *prefix, const char *suffix){
  return String(prefix) + String(value, ui_show_decimals() ? 1 : 0) + suffix;
}

// Formats a Celsius value in the unit selected on the screen.
String formatTemp(float celsius, const char *prefix){
  if(ui_use_fahrenheit()) return formatValue(celsius * 9.0 / 5.0 + 32.0, prefix, "°F");
  return formatValue(celsius, prefix, "°C");
}

#define BLE_FLASH_MS        1500
#define BLE_FLASH_PERIOD_MS 250

// Text for the screen, whose fonts have ASCII and the degree sign only:
// accented Latin letters (UTF-8 U+00C0-U+00FF) lose their accent, other
// non-ASCII characters become '?'.
static void screenText(const char *in, char *out, size_t size){
  // U+00C0 .. U+00FF; '?' where there is no plain letter.
  static const char latin1[] =
    "AAAAAAACEEEEIIII" "DNOOOOOxOUUUUYTs" "aaaaaaaceeeeiiii" "dnooooo/ouuuuyty";
  size_t n = 0;
  for(const unsigned char *c = (const unsigned char *)in; *c && n + 1 < size; ){
    if(*c < 0x80){ out[n++] = *c++; continue; }
    if(c[0] == 0xC3 && c[1] >= 0x80 && c[1] <= 0xBF){ out[n++] = latin1[c[1] - 0x80]; c += 2; continue; }
    if(c[0] == 0xC2 && c[1] == 0xB0){
      if(n + 2 >= size) break;
      out[n++] = (char)c[0];
      out[n++] = (char)c[1];
      c += 2;
      continue;
    }
    out[n++] = '?';
    c++;
    while((*c & 0xC0) == 0x80) c++;   // rest of the character
  }
  out[n] = '\0';
}

// Colours of the state line (setStateLabel).
#define STATE_GREY   0x9e9e9e
#define STATE_ORANGE 0xfb8c00
#define STATE_GREEN  0x43a047
#define STATE_BLUE   0x1e88e5
#define STATE_RED    0xe53935

void calculateLabels(void *param){
  initCycle = true;
  bool lastBleConnected = false;
  uint32_t bleConnectedAt = 0;
  bool lastBleFlashing = false;
  uint32_t lastBlePin = 0;
  String lastSetupReason;
  String lastProgressText;
  String lastIp, lastTempText, lastPressureText, lastTargetText, lastExtraText, lastBloomText, lastBrewText, lastExtractText, lastProfileStatusText;
  int lastStatus = -1;
  bool manualDone = false;   // the last manual power run reached its cut-off
  String lastStateText, lastTargetsText;
  uint32_t lastStateColor = 0;
  while(true){
    vTaskDelay( pdMS_TO_TICKS( 50 ));
    currentPressure = getCurrentPressure();
    currentTemp = getCurrentTemp();
    int status = getMokaStatus();

    // Build every label text first, without touching LVGL.
    String ip = getIp();
    String tempText = (currentTemp <= -50.0 || isnan(currentTemp)) ? String("DISC.") : formatTemp(currentTemp, "");
    // Pressure moves in thousandths of a bar, so it needs more precision than
    // temperatures; 1 decimal would freeze the label at "1.0bar".
    String pressureText = prepareLabel(currentPressure/100000, 3, " bar");
    String targetText, extraText, bloomText, brewText;
    String extractText = "EXTRACT";
    String profileStatusText;

    if(status == 1){
      bloomText="";
      brewText="";
      targetText = formatTemp(getTargetHeatingTemp(), "");
      extraText = "Boils at " + wholeDegrees(getBoilingTemp(currentPressure/100000));
    }
    else if(status == 2){
      targetText = formatTemp(getTargetBoilingTemp(), "");
      // The target's pressure is beside the extraction target.
      extraText = "";
      bloomText = (getBloomTime() == -1) ? String("OFF") : formatValue(getBloomTime(), "Bloom: ", "s");
      brewText = formatValue(getBrewTime(), "Brew: ", "s");
    }
    else if(status == 4){
      // PID calibration: its target and progress.
      targetText = formatTemp(pidTuneTarget(), "");
      extraText = pidTuneMessage();
      bloomText="";
      brewText="";
    }
    else if(status == 3){
      targetText = String(getManualPower()) + "%";
      extraText = "ON";
      bloomText="";
      brewText="";
    }
    else{
      // OFF: the bloom (the targets have their own rows). How the last brew
      // ended is on the state line.
      targetText = "OFF";
      double bloom = getBloomTargetTime();
      extraText = bloom > 0 ? "Bloom " + String((int)bloom) + " s" : String("");
      bloomText="";
      brewText="";
      // Result of a PID calibration that just finished or stopped.
      if(pidTunePhase() == PID_TUNE_DONE || pidTunePhase() == PID_TUNE_FAILED) extraText = pidTuneMessage();
    }
    // Power page (swiped to from the main screen): the target label shows the
    // power percentage instead of the target temperature.
    // Manual power page: the percentage, when it stops (boiling point now +
    // the cut-off from the settings), START / STOP.
    float manualCutoff = getBoilingPointNow() + getManualCutoff();
    if(ui_power_page()){
      targetText = String(status == 3 ? getManualPower() : ui_get_power_percent()) + "%";
      extraText = "Stops at " + wholeDegrees(manualCutoff);
      extractText = status == 3 ? "STOP" : "START";
    }
    // Profile page: which profile on the right (letter, name, details), what
    // happens now on the left (graph, temperature, state line).
    int profileElapsed = -1, profileSeconds = 0;
    if(ui_profile_page()){
      int profile = ui_get_selected_profile();
      if(profile < 0){
        targetText = "--";
        extraText = "No saved brews";
        profileStatusText = "Save one when\na brew ends";
      }
      else{
        targetText = String((char)('A' + profile));
        char name[BREW_NAME_SIZE];
        screenText(brewSlotName(profile), name, sizeof(name));
        extraText = name[0] ? String(name) : String("No name");
        profileSeconds = brewSlotSeconds(profile);
        profileElapsed = brewProfileElapsed();
        // Details: while it runs, its target now; otherwise its duration and
        // the temperatures it would use today (preheat > highest target),
        // then the adjustment, if any.
        String peak = wholeDegrees(brewSlotPeakTarget(profile));
        if(status == 1) profileStatusText = "Preheat to " + wholeDegrees(getTargetHeatingTemp()) + "\nThen up to " + peak;
        else if(status == 2) profileStatusText = formatTemp(getPidTarget(), "Target ") + "\nUp to " + peak;
        else if(status == 3) profileStatusText = String(getManualPower()) + "% power";
        else{
          char line[96];
          int s = profileSeconds;
          if(brewSlotMode(profile) == 3){
            snprintf(line, sizeof(line), "%d:%02d\nManual power %d%%", s / 60, s % 60, brewSlotPower(profile));
          }
          else{
            snprintf(line, sizeof(line), "%d:%02d\nPreheat %s\nExtract up to %s", s / 60, s % 60,
                     wholeDegrees(brewSlotPreheat(profile)).c_str(), peak.c_str());
          }
          profileStatusText = line;
          float offset = brewSlotOffset(profile);
          int power = brewSlotHeaterPower(profile);
          if(offset != 0 || power > 0){
            char adjust[40] = "";
            size_t n = 0;
            if(offset != 0) n += snprintf(adjust + n, sizeof(adjust) - n, "%+.1f\xC2\xB0", ui_use_fahrenheit() ? offset * 9 / 5 : offset);
            if(power > 0) n += snprintf(adjust + n, sizeof(adjust) - n, "%s%d%%", n ? "  " : "", power);
            if(brewSlotAdjustOnce(profile)) snprintf(adjust + n, sizeof(adjust) - n, " once");
            profileStatusText += String("\n") + adjust;
          }
        }
        if(brewProfileNeedsPreheat(profile)) extractText = "PREHEAT";
      }
    }

    // State line under the target, in its colour.
    String stateText = "OFF";
    uint32_t stateColor = STATE_GREY;
    char clock[24];
    if(isCalibrationHeating()){ stateText = "CALIBRATING"; stateColor = STATE_ORANGE; }
    else if(status == 1){
      bool ready = currentTemp >= getTargetHeatingTemp() - 0.5;
      stateText = ready ? "READY" : "PREHEATING";
      stateColor = ready ? STATE_GREEN : STATE_ORANGE;
    }
    else if(status == 2){
      int phase = getBrewPhase();
      if(phase == BREW_PHASE_HEATING){ stateText = "HEATING"; stateColor = STATE_ORANGE; }
      else{
        stateText = phase == BREW_PHASE_BLOOM ? "BLOOM" : "EXTRACTING";
        stateColor = phase == BREW_PHASE_BLOOM ? STATE_BLUE : STATE_RED;
        // Switched to manual at the time limit: no automatic stops now.
        if(getManualTakeover()) stateText = "MANUAL";
      }
      // Brew time since EXTRACT was pressed, as a profile's.
      int s = brewHistoryRunSeconds();
      if(s < 0) s = 0;
      snprintf(clock, sizeof(clock), " %d:%02d", s / 60, s % 60);
      stateText += clock;
    }
    else if(status == 3){
      int s = brewHistoryRunSeconds();
      if(s < 0) s = 0;
      snprintf(clock, sizeof(clock), " %d:%02d", s / 60, s % 60);
      stateText = String("HEATING") + clock;
      stateColor = STATE_RED;
    }
    else if(status == 4){ stateText = "PID CALIBRATION"; stateColor = STATE_ORANGE; }
    // A manual power run that stopped by itself at the cut-off.
    if(status == 3) manualDone = false;
    else if(lastStatus == 3 && status == 0 && currentTemp >= manualCutoff - 1) manualDone = true;
    else if(status != 0) manualDone = false;
    if(ui_power_page() && status == 0 && manualDone){
      stateText = "DONE: reached " + wholeDegrees(manualCutoff);
      stateColor = STATE_GREEN;
    }
    // How the last brew ended (the boiler ran low on water).
    if(!ui_power_page() && status == 0 && getBrewStopReason() != BREW_STOP_NONE){
      switch(getBrewStopReason()){
        case BREW_STOP_OVERSHOOT:    stateText = "ENDED: overshoot"; break;
        case BREW_STOP_LOW_WATER:    stateText = "ENDED: low water"; break;
        case BREW_STOP_PREHEAT_TIME: stateText = "PREHEAT: time limit"; break;
        default:                     stateText = "ENDED: time limit"; break;
      }
      stateColor = STATE_ORANGE;
    }
    // The time-limit question is on the screen (also for the web pages).
    int limitSeconds = getTimeLimitQuestion();
    if(limitSeconds > 0){
      stateText = "STILL BREWING? " + String(limitSeconds) + " s";
      stateColor = STATE_ORANGE;
    }
    if(ui_profile_page()){
      // A replay: elapsed of its total.
      if(status == 2 && profileElapsed >= 0 && getBrewPhase() != BREW_PHASE_HEATING){
        int e = profileElapsed < profileSeconds ? profileElapsed : profileSeconds;
        snprintf(clock, sizeof(clock), " %d:%02d / %d:%02d", e / 60, e % 60, profileSeconds / 60, profileSeconds % 60);
        stateText = String("EXTRACTING") + clock;
        stateColor = STATE_RED;
      }
    }

    // A boiling calibration message (running / result / refused) takes the
    // info line for a few seconds.
    float calibrationTemp;
    const char *calibration = calibrationMessage(&calibrationTemp);
    if(calibration[0] != '\0'){
      extraText = isnan(calibrationTemp) ? String(calibration) : formatTemp(calibrationTemp, calibration);
    }

    // The time-limit question's box: the brew's status with it.
    String limitStatus;
    if(limitSeconds > 0){
      int s = brewHistoryRunSeconds();
      if(s < 0) s = 0;
      char line[48];
      snprintf(line, sizeof(line), "Extracting %d:%02d, heater %d %%", s / 60, s % 60, (int)lroundf(getHeaterDuty() * 100));
      limitStatus = String(line) + "\n" + formatTemp(currentTemp, "") + formatTemp(getPidTarget(), " (target ") + ")";
    }

    // Apply only what changed.
    xSemaphoreTake(lvglMutex, portMAX_DELAY);
    ui_show_time_limit(limitSeconds, (int)lround(getBrewLimitExtend()), limitStatus.c_str());
    updateLabel(lastIp, ip, setCurrentIP);
    updateLabel(lastTempText, tempText, setCurrentTempLabel);
    updateLabel(lastPressureText, pressureText, setCurrentPressure);
    updateLabel(lastTargetText, targetText, setTargetTempLabel);
    updateLabel(lastExtraText, extraText, setExtraInfo);
    updateLabel(lastBloomText, bloomText, setProWeigth);
    updateLabel(lastBrewText, brewText, setProTemp);
    updateLabel(lastExtractText, extractText, setExtractButtonLabel);
    updateLabel(lastProfileStatusText, profileStatusText, setProfileStatusLabel);
    // Bottom buttons: filled = the next step, outlined = possible, greyed =
    // not now. Nothing starts without a temperature reading; OFF / STOP
    // always work.
    bool tempValid = !isnan(currentTemp) && currentTemp > -50.0;
    int preheatButton = ACTION_FILLED, mainButton = ACTION_FILLED;
    if(ui_power_page()){
      mainButton = (status == 3 || tempValid) ? ACTION_FILLED : ACTION_DISABLED;
    }
    else if(ui_profile_page()){
      mainButton = (ui_get_selected_profile() >= 0 && (tempValid || status != 0)) ? ACTION_FILLED : ACTION_DISABLED;
    }
    else{
      bool bloomPending = status == 2 && getBrewPhase() != BREW_PHASE_EXTRACTING && getBloomTargetTime() > 0;
      if(status == 2 || status == 3 || status == 4 || !tempValid) preheatButton = ACTION_DISABLED;
      else preheatButton = status == 0 ? ACTION_FILLED : ACTION_OUTLINED;
      if(status == 2) mainButton = bloomPending ? ACTION_FILLED : ACTION_DISABLED;
      else if(status == 3 || status == 4 || !tempValid) mainButton = ACTION_DISABLED;
      else if(status == 1) mainButton = currentTemp >= getTargetHeatingTemp() - 0.5 ? ACTION_FILLED : ACTION_OUTLINED;
      else mainButton = ACTION_OUTLINED;   // from cold is possible; PREHEAT is the next step
      if(bloomPending) extractText = "SKIP BLOOM";
    }
    ui_set_action_buttons(preheatButton, mainButton);
    // Extract page: both targets; starting a preheat / an extraction selects
    // its row for + / -.
    // What the extraction target adds to the ambient pressure (bar).
    float overAmbient = getPressureByTemp(getTargetBoilingTemp(), getCalibratedPressure()) - currentPressure / 100000;
    char overText[16];
    snprintf(overText, sizeof(overText), "%+.2f bar", overAmbient);
    String targetPressure = overText;
    String targetsText = targetValue(getTargetHeatingTemp()) + "|" + targetValue(getTargetBoilingTemp()) + "|" + targetPressure;
    if(initCycle || targetsText != lastTargetsText){
      ui_set_extract_targets(targetValue(getTargetHeatingTemp()).c_str(), targetValue(getTargetBoilingTemp()).c_str(),
                             targetPressure.c_str());
      lastTargetsText = targetsText;
    }
    if(status != lastStatus && (status == 1 || status == 2)) ui_select_extract_target(status == 2);
    if(initCycle || stateText != lastStateText || stateColor != lastStateColor){
      setStateLabel(stateText.c_str(), stateColor);
      apiSetStateLine(stateText.c_str(), stateColor);
      lastStateText = stateText;
      lastStateColor = stateColor;
    }
    // Blue square while a phone is connected over Bluetooth; it flashes for
    // BLE_FLASH_MS after connecting, to tell which MokaBot the phone joined.
    bool ble = bleConnected();
    if(ble && !lastBleConnected) bleConnectedAt = millis();
    bool flashing = ble && millis() - bleConnectedAt < BLE_FLASH_MS;
    if(initCycle || ble != lastBleConnected || flashing || lastBleFlashing){
      ui_set_ble_indicator(ble && (!flashing || ((millis() - bleConnectedAt) / BLE_FLASH_PERIOD_MS) % 2 == 0));
    }
    // Calibrations: progress box while running, then the result.
    String progressText;
    if(isCalibrationHeating()){
      progressText = "Boiling point calibration\nHeating until the water boils.\nNow: " + formatTemp(currentTemp, "") +
                     "\n\nTap here to cancel.";
    }
    else if(status == 4){
      progressText = String("PID calibration\n") + pidTuneMessage() + "\nNow: " + formatTemp(currentTemp, "") +
                     "\n\nTap here to cancel.";
    }
    else if(pidTunePhase() == PID_TUNE_DONE || pidTunePhase() == PID_TUNE_FAILED){
      progressText = String("PID calibration\n") + pidTuneMessage() + "\n\nTap here to close.";
    }
    else if(calibration[0] != '\0'){
      String result = isnan(calibrationTemp) ? String(calibration) : formatTemp(calibrationTemp, calibration);
      progressText = "Boiling point calibration\n" + result + "\n\nTap here to close.";
    }
    if(initCycle || progressText != lastProgressText){
      ui_set_progress_box(progressText.c_str());
      lastProgressText = progressText;
    }
    // WiFi setup portal: instructions box on the screen.
    String setupReason = wifiSetupReason();
    if(initCycle || setupReason != lastSetupReason){
      ui_set_setup_box(setupReason.c_str());
      lastSetupReason = setupReason;
    }
    // Profile page: the selected profile's curve and its replay.
    ui_update_profile_graph(ui_profile_page() ? ui_get_selected_profile() : -1, brewProfileElapsed(), currentTemp);
    // An extraction just ended (not a replayed profile, long enough to be a
    // brew): offer to save it as a profile.
    if(lastStatus == 2 && status == 0){
      int mode, seconds;
      float peak;
      bool fromProfile;
      if(brewHistoryLastBrew(&mode, &seconds, &peak, &fromProfile) && mode == 2 && !fromProfile && seconds >= 30){
        ui_offer_brew_save();
      }
    }
    lastStatus = status;
    uint32_t blePin = blePairingPin();
    if(blePin != lastBlePin){
      ui_set_ble_pin(blePin);
      lastBlePin = blePin;
    }
    lastBleConnected = ble;
    lastBleFlashing = flashing;
    xSemaphoreGive(lvglMutex);
    initCycle = false;
  }
}

void setup() {
  // Heater off before anything else (its pin floats until set).
  mokaHeaterOff();
  Serial.begin(115200);
#if defined(BOARD_WT32_SC01)
  if(psramFound()) mbedtls_platform_set_calloc_free(tlsCalloc, free);
  Serial.printf("PSRAM: %u bytes free\n", (unsigned)ESP.getFreePsram());
#endif
  displayInit();
  beepInit();
  // Saved backlight, volume and beep tone (settings panel).
  ui_load_device_settings();

  // Boot logo. LVGL only draws inside lv_timer_handler()/lv_refr_now(), so it
  // is rendered explicitly here, before the UI task exists.
  ui_initBoot();
  lv_refr_now(NULL);
  uint32_t bootStart = millis();

  initSensor();
  mokaInit();

  // Keep the logo up for at least a second, then switch to the main screen.
  while(millis() - bootStart < 1500){
    lv_timer_handler();
    delay(10);
  }
  currentPressure = getCurrentPressure();
  lvglMutex = xSemaphoreCreateMutex();
  // The main screen is built before the tasks that draw it (UI) and update
  // its labels (labels) start: building it takes longer than their first
  // cycle, and LVGL is not thread safe.
  ui_init();
  // I2C users (PID reads the BMP280, sensors, pressure) on CORE_I2C, with the
  // touch task; LVGL drawing and label updates alone on CORE_UI.
  // Records the brew curve for the brew page (before the web server starts).
  brewHistoryStart();
  // Every brew to the SD card, when the board has a slot and a card is in.
  brewLogStart();
  // 4096: the PID calibration's float maths and printf overflowed 2048
  // ("Stack canary watchpoint triggered (process)").
  xTaskCreatePinnedToCore(process, "process",4096, NULL, 5, &PIDTask, CORE_UI);
  xTaskCreatePinnedToCore(updateSensors, "sensors",4096, NULL, 5, &SensorTask, CORE_I2C);
  // 4096: the BMP read path plus ESP-IDF's I2C error logging (printf)
  // overflowed 2048 ("Stack canary watchpoint triggered (pressure)").
  xTaskCreatePinnedToCore(getAmbientData, "ambientData",4096, NULL, 4, &AmbientDataTask, CORE_I2C);
  xTaskCreatePinnedToCore(refreshUI, "UI",4096, NULL, 7, &UITask, CORE_UI);
  xTaskCreatePinnedToCore(calculateLabels, "labels",4096, NULL, 8, &LabelsTasks, CORE_UI);
  // No I2C; next to the WiFi stack (core 0) at low priority.
  xTaskCreatePinnedToCore(webserverService, "webserver",4096, NULL, 3, &WebserviceTask, CORE_I2C);
  // Bluetooth link for the Android app (no-op on boards built without MOKA_BLE).
  bleStart();
  initCycle = true;

}

// Serial commands (USB), for tuning without reflashing:
//   pid <P> <I> <D>   sets and saves the PID gains (like the settings page)
//   pid?              prints them
//   mem               prints the free memory (internal RAM and PSRAM)
//   bmp               prints the BMP280's registers and readings
//   sd ls [/dir], sd get /file   the SD card's files (sdBrowser.hpp)
// The moka's PIDLOG lines (see pidUpdate in moka.cpp) show the result.
static void serialCommand(const char *line){
  if(strncmp(line, "sd ", 3) == 0){
    sdSerialCommand(line + 3);
    return;
  }
  if(strcmp(line, "bmp") == 0){
    printBmpDiagnostics();
    return;
  }
  if(strcmp(line, "mem") == 0){
    // The internal RAM is the scarce one on the WT32-SC01: task stacks (an
    // OTA update needs an 8 KB block), WiFi and TLS live there.
    const uint32_t internal = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
    Serial.printf("MEM,internal free %u,largest %u,lowest %u,psram free %u,largest %u\n",
                  (unsigned)heap_caps_get_free_size(internal),
                  (unsigned)heap_caps_get_largest_free_block(internal),
                  (unsigned)heap_caps_get_minimum_free_size(internal),
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    return;
  }
  if(strncmp(line, "pid", 3) != 0) return;
  if(line[3] == ' '){
    // strtod, not sscanf: scanning floats with sscanf costs ~10 KB of flash.
    char *end;
    double values[3];
    const char *cursor = line + 4;
    int count = 0;
    for(; count < 3; count++){
      values[count] = strtod(cursor, &end);
      if(end == cursor) break;
      cursor = end;
    }
    if(count == 3 && values[0] >= 0 && values[0] <= 500 && values[1] >= 0 && values[1] <= 1 && values[2] >= 0){
      setPID(values[0], values[1], values[2]);
    }
  }
  else if(line[3] != '?') return;
  double pid[3];
  getPID(pid);
  Serial.printf("PIDSET,%.3f,%.6f,%.3f\n", pid[0], pid[1], pid[2]);
}

void loop() {
  static char line[64];
  static size_t length = 0;
  while(Serial.available()){
    char c = Serial.read();
    if(c == '\n' || c == '\r'){
      line[length] = '\0';
      if(length) serialCommand(line);
      length = 0;
    }
    else if(length < sizeof(line) - 1) line[length++] = c;
  }
  vTaskDelay(pdMS_TO_TICKS(100));
}

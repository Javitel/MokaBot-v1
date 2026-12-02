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
#include "logic/pressureSensor.hpp"
#include "logic/webserver.hpp"
#include "logic/brewHistory.hpp"
#include "logic/bleLink.hpp"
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
    String pressureText = prepareLabel(currentPressure/100000, 3, "bar");
    String targetText, extraText, bloomText, brewText;
    String extractText = "EXTRACT";
    String profileStatusText;

    if(status == 1){
      bloomText="";
      brewText="";
      targetText = formatTemp(getTargetHeatingTemp(), "");
      extraText = formatTemp(getBoilingTemp(currentPressure/100000), "Boils at: ");
    }
    else if(status == 2){
      targetText = formatTemp(getTargetBoilingTemp(), "");
      extraText = "Pressure: " + String(getPressureByTemp(getTargetBoilingTemp(),getCalibratedPressure())) + "bar";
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
      targetText = "OFF";
      // The last extraction ended by itself (see getBrewStopReason()).
      extraText = getBrewStopReason() == BREW_STOP_LOW_WATER ? "Ended: low water"
                : getBrewStopReason() == BREW_STOP_OVERSHOOT ? "Ended: overshoot" : "";
      // Result of a PID calibration that just finished or stopped.
      if(pidTunePhase() == PID_TUNE_DONE || pidTunePhase() == PID_TUNE_FAILED) extraText = pidTuneMessage();
      bloomText="";
      brewText="";
    }
    // Power page (swiped to from the main screen): the target label shows the
    // power percentage instead of the target temperature.
    if(ui_power_page()){
      targetText = String(ui_get_power_percent()) + "%";
      // Info line shows whether manual power is running.
      extraText = (status == 3) ? "ON" : "OFF";
    }
    // Profile page: the selected saved brew instead of a target.
    if(ui_profile_page()){
      int profile = ui_get_selected_profile();
      if(profile < 0){
        targetText = "Empty";
        extraText = "";
      }
      else{
        targetText = String((char)('A' + profile));
        int seconds = brewSlotSeconds(profile);
        int elapsed = brewProfileElapsed();
        char info[32];
        if(elapsed >= 0){
          // Replaying: progress of the saved brew.
          if(elapsed > seconds) elapsed = seconds;
          snprintf(info, sizeof(info), "%02d:%02d / %02d:%02d", elapsed / 60, elapsed % 60, seconds / 60, seconds % 60);
        }
        else{
          // The name given to the brew, with its duration when it fits on
          // the line; unnamed: duration and mode.
          char name[BREW_NAME_SIZE];
          screenText(brewSlotName(profile), name, sizeof(name));
          if(name[0] == '\0'){
            snprintf(info, sizeof(info), "%02d:%02d %s", seconds / 60, seconds % 60,
                     brewSlotMode(profile) == 3 ? "manual power" : "extraction");
          }
          else if(strlen(name) <= 14) snprintf(info, sizeof(info), "%s  %02d:%02d", name, seconds / 60, seconds % 60);
          else snprintf(info, sizeof(info), "%s", name);
        }
        extraText = info;
        // Under the target letter, where PREHEAT is on the extract page:
        // target temperature and mode. While OFF, the preheat temperature
        // the profile will start from.
        if(status == 1) profileStatusText = formatTemp(getTargetHeatingTemp(), "") + "\npreheating";
        else if(status == 2) profileStatusText = formatTemp(getPidTarget(), "") + "\nextracting";
        else if(status == 3) profileStatusText = String(getManualPower()) + "%\nmanual power";
        else{
          float preheat = brewSlotPreheat(profile);
          profileStatusText = (isnan(preheat) ? String("--") : formatTemp(preheat, "")) + "\noff";
        }
        // Ended early: the boiler ran low on water.
        if(status == 0 && getBrewStopReason() == BREW_STOP_OVERSHOOT) extraText = "Ended: overshoot";
        if(status == 0 && getBrewStopReason() == BREW_STOP_LOW_WATER) extraText = "Ended: low water";
        if(brewProfileNeedsPreheat(profile)) extractText = "PREHEAT";
      }
    }

    // A boiling calibration message (running / result / refused) takes the
    // info line for a few seconds.
    float calibrationTemp;
    const char *calibration = calibrationMessage(&calibrationTemp);
    if(calibration[0] != '\0'){
      extraText = isnan(calibrationTemp) ? String(calibration) : formatTemp(calibrationTemp, calibration);
    }

    // Apply only what changed.
    xSemaphoreTake(lvglMutex, portMAX_DELAY);
    updateLabel(lastIp, ip, setCurrentIP);
    updateLabel(lastTempText, tempText, setCurrentTempLabel);
    updateLabel(lastPressureText, pressureText, setCurrentPressure);
    updateLabel(lastTargetText, targetText, setTargetTempLabel);
    updateLabel(lastExtraText, extraText, setExtraInfo);
    updateLabel(lastBloomText, bloomText, setProWeigth);
    updateLabel(lastBrewText, brewText, setProTemp);
    updateLabel(lastExtractText, extractText, setExtractButtonLabel);
    updateLabel(lastProfileStatusText, profileStatusText, setProfileStatusLabel);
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
  // I2C users (PID reads the BMP280, sensors, pressure) on CORE_I2C, with the
  // touch task; LVGL drawing and label updates alone on CORE_UI.
  // Records the brew curve for the brew page (before the web server starts).
  brewHistoryStart();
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
  ui_init();
  // Bluetooth link for the Android app (no-op on boards built without MOKA_BLE).
  bleStart();
  initCycle = true;

}

// Serial commands (USB), for tuning without reflashing:
//   pid <P> <I> <D>   sets and saves the PID gains (like the settings page)
//   pid?              prints them
// The moka's PIDLOG lines (see pidUpdate in moka.cpp) show the result.
static void serialCommand(const char *line){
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

#include "api.hpp"
#include "ui.h"
#include "logic/moka.hpp"
#include "logic/pressureSensor.hpp"
#include "logic/ota.hpp"
#include "logic/brewHistory.hpp"
#include "logic/webserver.hpp"
#include "logic/brewLog.hpp"
#include "devices/beep.hpp"
#include "logic/sdBrowser.hpp"

const char *const API_GET_PATHS[] = {
  "/temperature", "/brewInfo", "/brewHistory", "/brewSlots", "/brewSlot",
  "/settingsInfo", "/set", "/pidTune", "/brewLogs", "/brewLog", nullptr
};
const char *const API_POST_PATHS[] = {
  "/brewSave", "/brewRename", "/brewAdjust", "/brewDelete", "/brewImport", "/pidTune", "/pidDefaults",
  "/timeLimit", nullptr
};

// ---- Query string arguments ----

static int hexValue(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

// Decodes %XX escapes and '+' (space), as browsers encode query strings.
static String urlDecode(const String &text) {
  String out;
  out.reserve(text.length());
  for (size_t k = 0; k < text.length(); k++) {
    char c = text[k];
    if (c == '+') out += ' ';
    else if (c == '%' && k + 2 < text.length() && hexValue(text[k + 1]) >= 0 && hexValue(text[k + 2]) >= 0) {
      out += (char)(hexValue(text[k + 1]) * 16 + hexValue(text[k + 2]));
      k += 2;
    }
    else out += c;
  }
  return out;
}

bool ApiQueryArgs::find(const char *name, String *value) const {
  int start = 0;
  while (start <= (int)query.length()) {
    int end = query.indexOf('&', start);
    if (end < 0) end = query.length();
    int equals = query.indexOf('=', start);
    bool hasValue = equals >= 0 && equals < end;
    String key = urlDecode(query.substring(start, hasValue ? equals : end));
    if (key == name) {
      if (value) *value = hasValue ? urlDecode(query.substring(equals + 1, end)) : String();
      return true;
    }
    start = end + 1;
  }
  return false;
}

bool ApiQueryArgs::has(const char *name) const {
  return find(name, nullptr);
}

String ApiQueryArgs::get(const char *name) const {
  String value;
  find(name, &value);
  return value;
}

// ---- JSON helpers ----

// Appends value as a JSON string literal (quotes, backslashes and control
// characters escaped).
static void appendJsonString(String &json, const String &value) {
  json += '"';
  for (size_t k = 0; k < value.length(); k++) {
    char c = value[k];
    if (c == '"' || c == '\\') { json += '\\'; json += c; }
    else if ((unsigned char)c < 0x20) { char esc[8]; snprintf(esc, sizeof(esc), "\\u%04x", c); json += esc; }
    else json += c;
  }
  json += '"';
}

// Appends "name":value to a JSON object body; NaN becomes null.
// decimals < 0 uses %g with 10 significant digits (for very small values).
static void appendJson(String &json, const char *name, double value, int decimals = 6) {
  char str[64];
  if (isnan(value)) snprintf(str, sizeof(str), "\"%s\":null", name);
  else if (decimals < 0) snprintf(str, sizeof(str), "\"%s\":%.10g", name, value);
  else snprintf(str, sizeof(str), "\"%s\":%.*f", name, decimals, value);
  if (json.length() > 1) json += ",";
  json += str;
}

// {"temp":C,"pressure":bar,"status":0-4,"duty":0-1 (average since the last
//  request),"ambient":C,
//  "target","error","p","i":... (null unless the PID drives the heater),
//  "paused":0/1}. p and i are the PID's shares of the heater output (%).
static String retrieveData() {
  String json = "{";
  float temp = getCurrentTemp();
  appendJson(json, "temp", temp);
  appendJson(json, "pressure", brewInternalPressure());
  appendJson(json, "status", getMokaStatus(), 0);
  // Average since the previous request, so no pulse is missed between them.
  appendJson(json, "duty", getHeaterAverage(), 3);
  appendJson(json, "ambient", getAmbientTemp(), 1);
  float pShare, iShare;
  bool paused;
  bool pid = getPidState(&pShare, &iShare, &paused);
  float target = getPidTarget();
  appendJson(json, "target", pid ? target : NAN, 2);
  appendJson(json, "error", pid ? target - temp : NAN, 2);
  appendJson(json, "p", pid ? pShare : NAN, 1);
  appendJson(json, "i", pid ? iShare : NAN, 1);
  appendJson(json, "paused", pid && paused ? 1 : 0, 0);
  json += "}";
  return json;
}

// {"temp":<C>,"pressure":<bar>,"time":<brew seconds>,"status":<moka status>}
// The screen's state line, copied under a lock: the label task writes it,
// the web server and Bluetooth tasks read it.
static portMUX_TYPE stateLineLock = portMUX_INITIALIZER_UNLOCKED;
static char stateLineText[48] = "OFF";
static uint32_t stateLineColor = 0x9e9e9e;

void apiSetStateLine(const char *text, uint32_t color) {
  portENTER_CRITICAL(&stateLineLock);
  strlcpy(stateLineText, text, sizeof(stateLineText));
  stateLineColor = color;
  portEXIT_CRITICAL(&stateLineLock);
}

// Live readouts of the brew page: temperatures in Celsius, pressures in bar.
static String retrieveExtractionData() {
  char state[sizeof(stateLineText)];
  uint32_t color;
  portENTER_CRITICAL(&stateLineLock);
  memcpy(state, stateLineText, sizeof(state));
  color = stateLineColor;
  portEXIT_CRITICAL(&stateLineLock);

  String json = "{";
  appendJson(json, "temp", getCurrentTemp());
  appendJson(json, "pressure", brewInternalPressure());
  appendJson(json, "ambient", getCurrentPressure() / 100000, 3);
  appendJson(json, "time", getBrewTime());
  appendJson(json, "status", getMokaStatus());
  appendJson(json, "phase", getBrewPhase(), 0);
  appendJson(json, "elapsed", brewHistoryRunSeconds(), 0);
  // The PID's target now (none while OFF or in manual power), and the two
  // targets set on the screen's Extract page.
  float pidShare, iShare;
  bool paused;
  appendJson(json, "target", getPidState(&pidShare, &iShare, &paused) ? getPidTarget() : NAN, 2);
  appendJson(json, "preheatTarget", getTargetHeatingTemp(), 2);
  appendJson(json, "extractTarget", getTargetBoilingTemp(), 2);
  // What the extraction target adds to the ambient pressure (as the screen).
  appendJson(json, "extractOver", getPressureByTemp(getTargetBoilingTemp(), getCalibratedPressure()) -
                                  getCurrentPressure() / 100000, 3);
  // The time-limit question (seconds left, 0: none; the brew page shows the
  // screen's box), the "+N s" it offers, manual takeover, heater duty %.
  appendJson(json, "limitAsk", getTimeLimitQuestion(), 0);
  appendJson(json, "limitExtend", getBrewLimitExtend(), 0);
  appendJson(json, "manual", getManualTakeover() ? 1 : 0, 0);
  appendJson(json, "heater", getHeaterDuty() * 100, 0);
  json += ",\"state\":";
  appendJsonString(json, state);
  char hex[24];
  snprintf(hex, sizeof(hex), ",\"stateColor\":\"#%06lx\"", (unsigned long)color);
  json += hex;
  json += "}";
  return json;
}

// All settings values as JSON, keyed by the settings form input ids.
static String retrieveSettings() {
  String json = "{";
  double current[6];
  getPID(current);
  appendJson(json, "PVal", current[0]);
  appendJson(json, "IVal", current[1]);
  appendJson(json, "DVal", current[2]);
  getResistorValues(current);
  appendJson(json, "RVal", current[0]);
  appendJson(json, "SHA", current[1], -1);
  appendJson(json, "SHB", current[2], -1);
  appendJson(json, "SHC", current[3], -1);
  appendJson(json, "BloomTime", getBloomTargetTime());
  appendJson(json, "BoilTemp", getBoilingTemp(getCurrentPressure()/100000), 2);
  appendJson(json, "BloomOffset", getBloomOffset());
  appendJson(json, "ManualCutoff", getManualCutoff(), 0);
  appendJson(json, "PreheatOffset", getPreheatOffset());
  // Celsius; the page shows it in Fahrenheit when the screen uses it.
  appendJson(json, "OvershootMargin", getOvershootMargin());
  appendJson(json, "OvershootSeconds", getOvershootSeconds(), 0);
  appendJson(json, "PreheatLimit", getPreheatLimit(), 1);
  appendJson(json, "BrewLimit", getBrewLimit(), 1);
  appendJson(json, "BrewLimitAsk", getBrewLimitAsk() ? 1 : 0, 0);
  appendJson(json, "BrewLimitExtend", getBrewLimitExtend(), 0);
  appendJson(json, "LowWaterRatio", getLowWaterRatio(), 1);
  appendJson(json, "OvershootStop", getOvershootStop() ? 1 : 0, 0);
  appendJson(json, "LowWaterStop", getLowWaterStop() ? 1 : 0, 0);
  // The board has an SD card slot: the pages link to /files.
  appendJson(json, "SdSlot", brewLogHasSlot() ? 1 : 0, 0);
  appendJson(json, "LowWaterHold", getLowWaterHold(), 0);
  // Celsius; the page shows it in Fahrenheit when the screen uses it.
  appendJson(json, "LowWaterBelow", getLowWaterBelow(), 1);
  appendJson(json, "HeaterPower", getHeaterPower(), 0);
  appendJson(json, "PidTuneOffset", getPidTuneOffset(), 1);
  appendJson(json, "Fahrenheit", ui_use_fahrenheit() ? 1 : 0, 0);
  appendJson(json, "Decimals", ui_show_decimals() ? 1 : 0, 0);
  // Screen settings panel: backlight, sound, modes (bit 0 extract, 1 manual
  // power, 2 profile).
  appendJson(json, "Backlight", ui_get_backlight(), 0);
  appendJson(json, "Volume", ui_get_volume(), 0);
  appendJson(json, "BeepTone", ui_get_beep_tone(), 0);
  // Which sounds play (0/1 each, the screen's Sound tab).
  int sounds = ui_get_sounds();
  appendJson(json, "SoundTap", (sounds & BEEP_SOUND_CLICK) ? 1 : 0, 0);
  appendJson(json, "SoundLongPress", (sounds & BEEP_SOUND_LONG) ? 1 : 0, 0);
  appendJson(json, "SoundPreheat", (sounds & BEEP_SOUND_PREHEAT) ? 1 : 0, 0);
  appendJson(json, "SoundBrewEnd", (sounds & BEEP_SOUND_END) ? 1 : 0, 0);
  appendJson(json, "BootMode", ui_get_boot_mode(), 0);
  int modes = ui_get_modes_shown();
  appendJson(json, "ModeExtract", (modes & 1) ? 1 : 0, 0);
  appendJson(json, "ModePower", (modes & 2) ? 1 : 0, 0);
  appendJson(json, "ModeProfile", (modes & 4) ? 1 : 0, 0);
  char hex[32];
  snprintf(hex, sizeof(hex), ",\"ButtonColor\":\"#%06lx\"", (unsigned long)ui_get_button_color());
  json += hex;
  json += ",\"DeviceName\":";
  appendJsonString(json, getDeviceName());
  // The WiFi password is never sent back.
  json += ",\"WifiSsid\":";
  appendJsonString(json, getWifiSsid());
  json += ",\"OtaUrl\":";
  appendJsonString(json, otaGetUrl());
  json += ",\"OtaDefaultUrl\":";
  appendJsonString(json, otaDefaultUrl());
  json += ",\"OtaFile\":";
  appendJsonString(json, otaFirmwareFile());
  json += "}";
  return json;
}

// ---- /set ----

// Reads a "#rrggbb" / "rrggbb" query argument. Returns false if missing or invalid.
static bool readHexColorArg(const ApiArgs &args, const char *name, uint32_t &out) {
  if (!args.has(name)) return false;
  String value = args.get(name);
  if (value.startsWith("#")) value = value.substring(1);
  if (value.length() != 6) return false;
  for (size_t k = 0; k < value.length(); k++) {
    if (!isxdigit((unsigned char)value[k])) return false;
  }
  out = strtoul(value.c_str(), nullptr, 16);
  return true;
}

// Reads a numeric query argument. Returns false if missing, empty or below minVal.
static bool readArg(const ApiArgs &args, const char *name, double minVal, double &out) {
  if (!args.has(name)) return false;
  String value = args.get(name);
  if (value.length() == 0) return false;
  double parsed = value.toDouble();
  if (parsed < minVal) return false;
  out = parsed;
  return true;
}

static void applySettings(const ApiArgs &args) {
  double value;

  // PID
  double pid[3];
  getPID(pid);
  bool pidChanged = false;
  pidChanged |= readArg(args, "PVal", 0.0, pid[0]);
  pidChanged |= readArg(args, "IVal", 0.0, pid[1]);
  pidChanged |= readArg(args, "DVal", 0.0, pid[2]);
  if (pidChanged) setPID(pid[0], pid[1], pid[2]);

  // Resistors
  double resistors[6];
  getResistorValues(resistors);
  bool resistorsChanged = false;
  resistorsChanged |= readArg(args, "RVal", 0.0, resistors[0]);
  resistorsChanged |= readArg(args, "SHA", -1.0, resistors[1]);
  resistorsChanged |= readArg(args, "SHB", -1.0, resistors[2]);
  resistorsChanged |= readArg(args, "SHC", -1.0, resistors[3]);
  if (resistorsChanged) setResistorValues(resistors[0], resistors[1], resistors[2], resistors[3]);

  // Bloom / boil
  if (readArg(args, "BloomTime", 0.0, value)) setBloomTime(value);
  if (readArg(args, "BoilTemp", 0.0, value)) overrideBoiling(value);
  if (readArg(args, "BloomOffset", -20.0, value)) setBloomOffset(value);
  // Clamped to -10..0 by setPreheatOffset().
  if (readArg(args, "PreheatOffset", -1e9, value)) setPreheatOffset(value);
  // Celsius (converted by the page); clamped to 0.7..10 by setOvershootMargin().
  if (readArg(args, "OvershootMargin", 0.0, value)) setOvershootMargin(value);
  // Window in seconds, clamped to 0..60 by setOvershootSeconds().
  if (readArg(args, "OvershootSeconds", 0.0, value)) setOvershootSeconds(value);
  // Minutes; 0 = no limit, otherwise clamped to 1..60.
  if (readArg(args, "PreheatLimit", 0.0, value)) setPreheatLimit(value);
  if (readArg(args, "BrewLimit", 0.0, value)) setBrewLimit(value);
  if (readArg(args, "BrewLimitAsk", 0.0, value)) setBrewLimitAsk(value != 0);
  if (readArg(args, "BrewLimitExtend", 0.0, value)) setBrewLimitExtend(value);
  // 0 = off; otherwise clamped to 1.2..5 by setLowWaterRatio().
  if (readArg(args, "LowWaterRatio", 0.0, value)) setLowWaterRatio(value);
  // End conditions on (1) or off (0).
  if (readArg(args, "OvershootStop", 0.0, value)) setOvershootStop(value != 0);
  if (readArg(args, "LowWaterStop", 0.0, value)) setLowWaterStop(value != 0);
  // Seconds, clamped to 0..600; Celsius (converted by the page), 0.5..10.
  if (readArg(args, "LowWaterHold", 0.0, value)) setLowWaterHold(value);
  if (readArg(args, "LowWaterBelow", 0.0, value)) setLowWaterBelow(value);
  // Clamped to 10..100 % by setHeaterPower().
  if (readArg(args, "HeaterPower", 0.0, value)) setHeaterPower(value);
  // Clamped to -15..0 by setPidTuneOffset().
  if (readArg(args, "PidTuneOffset", -1e9, value)) setPidTuneOffset(value);
  // Any integer, negative or positive.
  if (readArg(args, "ManualCutoff", -1e9, value)) setManualCutoff((int)lround(value));

  // UI
  uint32_t buttonColor;
  if (readHexColorArg(args, "ButtonColor", buttonColor)) ui_set_button_color(buttonColor);
  if (readArg(args, "Fahrenheit", 0.0, value)) ui_set_use_fahrenheit(value != 0);
  if (readArg(args, "Decimals", 0.0, value)) ui_set_show_decimals(value != 0);
  // Clamped by the UI: backlight 5-100 %, volume 0-100 %, tone 500-4000 Hz.
  if (readArg(args, "Backlight", 0.0, value)) ui_set_backlight((int)value);
  if (readArg(args, "Volume", 0.0, value)) ui_set_volume((int)value);
  if (readArg(args, "BeepTone", 0.0, value)) ui_set_beep_tone((int)value);
  if (readArg(args, "SoundTap", 0.0, value)) ui_set_sound(BEEP_SOUND_CLICK, value != 0);
  if (readArg(args, "SoundLongPress", 0.0, value)) ui_set_sound(BEEP_SOUND_LONG, value != 0);
  if (readArg(args, "SoundPreheat", 0.0, value)) ui_set_sound(BEEP_SOUND_PREHEAT, value != 0);
  if (readArg(args, "SoundBrewEnd", 0.0, value)) ui_set_sound(BEEP_SOUND_END, value != 0);
  // Modes shown: each one present changes its bit; at least one stays shown
  // and the boot mode moves to a shown one (applied together by the UI).
  {
    static const char *const modeArgs[3] = { "ModeExtract", "ModePower", "ModeProfile" };
    int modes = ui_get_modes_shown();
    bool modesGiven = false;
    for (int k = 0; k < 3; k++) {
      if (readArg(args, modeArgs[k], 0.0, value)) {
        modesGiven = true;
        if (value != 0) modes |= 1 << k;
        else modes &= ~(1 << k);
      }
    }
    if (modesGiven) ui_set_modes_shown(modes);
  }
  if (readArg(args, "BootMode", 0.0, value)) ui_set_boot_mode((int)value);

  // Network (an invalid name is ignored; the page shows the stored one)
  if (args.has("DeviceName")) setDeviceName(args.get("DeviceName").c_str());
  // WiFi credentials (empty fields are not sent: the password stays unchanged).
  if (args.has("WifiSsid") || args.has("WifiPassword")) {
    String ssid = args.get("WifiSsid"), password = args.get("WifiPassword");
    setWifiCredentials(args.has("WifiSsid") ? ssid.c_str() : nullptr,
                       args.has("WifiPassword") ? password.c_str() : nullptr);
  }

  // OTA
  if (args.has("OtaUrl")) otaSetUrl(args.get("OtaUrl"));
}

// ---- Dispatch ----

static void respond(ApiResponse &out, int status, const char *type, const String &body) {
  out.status = status;
  out.contentType = type;
  out.body = body;
}

static bool listed(const char *const *paths, const String &path) {
  for (int k = 0; paths[k]; k++) {
    if (path == paths[k]) return true;
  }
  return false;
}

bool apiHandle(const String &method, const String &path, const ApiArgs &args,
               const String &body, ApiResponse &out) {
  bool isGet = listed(API_GET_PATHS, path);
  bool isPost = listed(API_POST_PATHS, path);
  if (!isGet && !isPost) return false;
  if (!(isGet && method == "GET") && !(isPost && method == "POST")) {
    respond(out, 405, "text/plain", "Method not allowed");
    return true;
  }

  if (path == "/temperature") respond(out, 200, "application/json", retrieveData());
  else if (path == "/brewInfo") respond(out, 200, "application/json", retrieveExtractionData());
  else if (path == "/settingsInfo") respond(out, 200, "application/json", retrieveSettings());
  else if (path == "/brewSlots") respond(out, 200, "application/json", brewSlotsJson());
  // POST /pidDefaults: back to the firmware's default P, I and D.
  else if (path == "/pidDefaults") {
    resetPidDefaults();
    double pid[3];
    getDefaultPID(pid);
    char text[96];
    snprintf(text, sizeof(text), "PID reset to defaults: P %.2f, I %.5f, D %.2f", pid[0], pid[1], pid[2]);
    respond(out, 200, "text/plain", text);
  }
  // GET /pidTune: {"ready":bool,"phase":0-4,"message":"...","target":C,"temp":C,"ambient":C}
  // POST /pidTune?action=start|cancel
  else if (path == "/pidTune" && method == "GET") {
    static const char *const PHASES[] = { "idle", "heating", "settling", "done", "failed" };
    int phase = pidTunePhase();
    String json = "{\"ready\":";
    json += pidTuneReady() ? "true" : "false";
    json += ",\"phase\":\"";
    json += PHASES[phase >= 0 && phase <= 4 ? phase : 0];
    json += "\",\"message\":";
    appendJsonString(json, pidTuneMessage());
    appendJson(json, "target", pidTuneTarget(), 1);
    appendJson(json, "temp", getCurrentTemp(), 1);
    appendJson(json, "ambient", getAmbientTemp(), 1);
    json += "}";
    respond(out, 200, "application/json", json);
  }
  else if (path == "/pidTune") {
    String action = args.get("action");
    if (action == "cancel") {
      pidTuneCancel();
      respond(out, 200, "text/plain", "PID calibration cancelled");
    }
    else if (action == "start" && pidTuneStart()) {
      respond(out, 200, "text/plain", "PID calibration started");
    }
    else if (action == "start") {
      respond(out, 409, "text/plain", "Start condition not met: the moka must be OFF and the water at most 10 C above the room");
    }
    else {
      respond(out, 400, "text/plain", "Unknown action");
    }
  }
  else if (path == "/set") {
    applySettings(args);
    respond(out, 200, "text/plain", "OK");
  }
  // GET /brewHistory?session=S&from=N: the recorded brew samples (all of them
  // for a new session, otherwise only those from index N).
  // Brew logs saved on the SD card (boards with a slot).
  else if (path == "/brewLogs") {
    String body;
    int status = sdBrewLogList(body);
    respond(out, status, status == 200 ? "application/json" : "text/plain", body);
  }
  else if (path == "/brewLog") {
    // Read straight into the response: a log can be several hundred KB.
    out.status = sdBrewLogRead(args.has("name") ? args.get("name") : String(), out.body);
    out.contentType = "text/plain";
  }
  else if (path == "/brewHistory") {
    long session = args.has("session") ? args.get("session").toInt() : -1;
    long from = args.has("from") ? args.get("from").toInt() : 0;
    respond(out, 200, "application/json", brewHistoryJson(session, from));
  }
  // GET /brewSlot?slot=A|B|C: the samples of the brew saved in that slot.
  else if (path == "/brewSlot") {
    String slot = args.get("slot");
    String json = slot.length() == 1 ? brewSlotJson(slot[0]) : String();
    if (json.length() == 0) respond(out, 404, "text/plain", "Empty slot");
    else respond(out, 200, "application/json", json);
  }
  // POST /brewSave?slot=A|B|C[&name=N]: saves the finished brew into that slot.
  else if (path == "/brewSave") {
    String slot = args.get("slot");
    String name = args.get("name");
    BrewSlotResult result = slot.length() == 1 ? brewHistorySaveSlot(slot[0], name.c_str()) : BREW_SLOT_INVALID;
    switch (result) {
      case BREW_SLOT_SAVED:   respond(out, 200, "text/plain", "Saved to slot " + slot); break;
      case BREW_SLOT_INVALID: respond(out, 400, "text/plain", "Unknown slot"); break;
      case BREW_SLOT_NOT_OFF: respond(out, 409, "text/plain", "Switch the moka OFF first"); break;
      case BREW_SLOT_EMPTY:   respond(out, 404, "text/plain", "No finished brew to save"); break;
      default:                respond(out, 500, "text/plain", "Could not write the slot"); break;
    }
  }
  // POST /brewRename?slot=A|B|C&name=N: names the brew saved in that slot.
  else if (path == "/brewRename") {
    String slot = args.get("slot");
    String name = args.get("name");
    BrewSlotResult result = slot.length() == 1 ? brewHistoryRenameSlot(slot[0], name.c_str()) : BREW_SLOT_INVALID;
    switch (result) {
      case BREW_SLOT_SAVED:   respond(out, 200, "text/plain", name.length() ? "Renamed slot " + slot : "Name removed from slot " + slot); break;
      case BREW_SLOT_INVALID: respond(out, 400, "text/plain", "Unknown slot"); break;
      case BREW_SLOT_EMPTY:   respond(out, 404, "text/plain", "Slot " + slot + " is empty"); break;
      default:                respond(out, 500, "text/plain", "Could not write the slot"); break;
    }
  }
  // POST /brewAdjust?slot=A|B|C&offset=C&heaterPower=P: saves an adjustment
  // with that profile (offset +-5 C; heater power 50-100 %, 0 = as brewed).
  else if (path == "/brewAdjust") {
    String slot = args.get("slot");
    BrewSlotResult result = slot.length() == 1
      ? brewHistoryAdjustSlot(slot[0], args.get("offset").toFloat(), args.get("heaterPower").toInt())
      : BREW_SLOT_INVALID;
    switch (result) {
      case BREW_SLOT_SAVED:   respond(out, 200, "text/plain", "Adjustment saved with slot " + slot); break;
      case BREW_SLOT_INVALID: respond(out, 400, "text/plain", "Unknown slot"); break;
      case BREW_SLOT_EMPTY:   respond(out, 404, "text/plain", "Slot " + slot + " is empty"); break;
      default:                respond(out, 500, "text/plain", "Could not write the slot"); break;
    }
  }
  // POST /brewImport?slot=A|B|C&mode=2|3&power=P[&preheatDelta=C][&name=N][&offset=C&heaterPower=P], body: the samples, one per
  // line (see brewHistoryImportSlot); the settings page converts an exported
  // .json file into this.
  else if (path == "/brewImport") {
    String slot = args.get("slot");
    BrewSlotResult result = slot.length() == 1
      ? brewHistoryImportSlot(slot[0], args.get("mode").toInt(), args.get("power").toInt(),
                              args.has("preheatDelta") && args.get("preheatDelta").length() > 0
                                ? args.get("preheatDelta").toFloat() : NAN,
                              args.get("name").c_str(),
                              args.get("offset").length() ? args.get("offset").toFloat() : 0.0f,
                              args.get("heaterPower").toInt(), body.c_str())
      : BREW_SLOT_INVALID;
    switch (result) {
      case BREW_SLOT_SAVED:    respond(out, 200, "text/plain", "Imported into slot " + slot); break;
      case BREW_SLOT_INVALID:  respond(out, 400, "text/plain", "Unknown slot"); break;
      case BREW_SLOT_NOT_OFF:  respond(out, 409, "text/plain", "Switch the moka OFF first"); break;
      case BREW_SLOT_BAD_DATA: respond(out, 400, "text/plain", "Not a valid MokaBot brew file"); break;
      default:                 respond(out, 500, "text/plain", "Could not write the slot"); break;
    }
  }
  // POST /brewDelete?slot=A|B|C: deletes the brew saved in that slot.
  // POST /timeLimit?answer=extend|manual|stop: the time-limit question.
  else if (path == "/timeLimit") {
    String answer = args.get("answer");
    int code = answer == "extend" ? TIME_LIMIT_EXTEND : answer == "manual" ? TIME_LIMIT_MANUAL :
               answer == "stop" ? TIME_LIMIT_STOP : 0;
    if (code == 0) respond(out, 400, "text/plain", "answer: extend, manual or stop");
    else if (answerTimeLimit(code)) respond(out, 200, "text/plain", "OK");
    else respond(out, 409, "text/plain", "Nothing is being asked");
  }
  else if (path == "/brewDelete") {
    String slot = args.get("slot");
    BrewSlotResult result = slot.length() == 1 ? brewHistoryDeleteSlot(slot[0]) : BREW_SLOT_INVALID;
    switch (result) {
      case BREW_SLOT_SAVED:   respond(out, 200, "text/plain", "Slot " + slot + " deleted"); break;
      case BREW_SLOT_INVALID: respond(out, 400, "text/plain", "Unknown slot"); break;
      default:                respond(out, 500, "text/plain", "Could not delete the slot"); break;
    }
  }
  return true;
}

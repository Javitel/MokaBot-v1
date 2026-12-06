#include "ota.hpp"
#include <WiFi.h>
#include <WiFiClient.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include "logic/httpsProxy.hpp"
#include <HTTPUpdate.h>
#include <Update.h>
#include <Preferences.h>
#include "logic/prefsLock.hpp"
#include "logic/moka.hpp"
#include "taskCores.hpp"

#ifndef FIRMWARE_VERSION
#define FIRMWARE_VERSION "dev"
#endif

// Firmware file for this board, appended to the configured base URL, so one
// server folder can hold the images of every board. Normally defined by
// ota-images.py from `custom_ota_firmware` in platformio.ini (the same name
// the build copies firmware.bin to); these are fallbacks.
#ifndef OTA_FIRMWARE_FILE
#if defined(BOARD_WAVESHARE_S3_TOUCH_LCD_35B)
#define OTA_FIRMWARE_FILE "waveshare-s3-touch-lcd-3.5b.bin"
#elif defined(BOARD_WAVESHARE_S3_TOUCH_LCD_35)
#define OTA_FIRMWARE_FILE "waveshare-s3-touch-lcd-3.5.bin"
#elif defined(BOARD_JC3248W535)
#define OTA_FIRMWARE_FILE "jc3248w535.bin"
#else
#define OTA_FIRMWARE_FILE "wt32-sc01.bin"
#endif
#endif

#define OTA_PREFS_NAMESPACE "my-app"
#define OTA_URL_KEY         "otaUrl"
// Folder used until another one is saved from the settings page: the files of
// the latest GitHub Release (<name>.bin and <name>.version, attached by
// .github/workflows/release.yml). GitHub redirects these links to the release's
// asset storage; redirects are followed.
#define OTA_DEFAULT_URL     "https://github.com/Javitel/MokaBot-v1/releases/latest/download/"
// How long the final status (error / up to date) stays on screen.
#define OTA_RESULT_SHOW_MS     5000
// How long a found update waits for the user to confirm it.
#define OTA_CONFIRM_TIMEOUT_MS 60000
#define OTA_WAIT_STEP_MS       100

static volatile bool otaRunning = false;
static volatile bool otaShowing = false;
static volatile int otaPercent = -1;
static volatile bool otaAwaiting = false;
static volatile bool otaOfferReinstall = false;
static volatile bool otaConfirmRequested = false;
static volatile bool otaCancelRequested = false;
static char availableVersion[32] = "";
static char otaStatus[32] = "";
// The HTTPS pages were paused by otaStartCheck() to make room for the task:
// the task restarts them when it ends.
static volatile bool httpsPausedForOta = false;
// A check that could not start (no memory for its task): its message stays
// on screen until then (millis()), or until Cancel.
static volatile uint32_t otaFailShownUntil = 0;

static void setStatus(const char *text){
  strlcpy(otaStatus, text, sizeof(otaStatus));
}

// Earlier default folders. The settings form sends the folder it shows, so a
// device whose settings were saved stored the default of that time
// explicitly; these mean "the default" and follow it.
static const char *const OTA_OLD_DEFAULT_URLS[] = {
  "https://github.com/Javitel/MokaBot-v1/raw/refs/heads/main/build/",
  nullptr
};

static bool isDefaultUrl(String url){
  url.trim();
  if(!url.endsWith("/")) url += "/";
  if(url == OTA_DEFAULT_URL) return true;
  for(int k = 0; OTA_OLD_DEFAULT_URLS[k]; k++){
    if(url == OTA_OLD_DEFAULT_URLS[k]) return true;
  }
  return false;
}

String otaGetUrl(){
  Preferences prefs;
  prefsLock(); prefs.begin(OTA_PREFS_NAMESPACE, true);
  String url = prefs.getString(OTA_URL_KEY, OTA_DEFAULT_URL);
  prefs.end(); prefsUnlock();
  if(url.length() == 0 || isDefaultUrl(url)) url = OTA_DEFAULT_URL;
  return url;
}

// The default (current or earlier) is stored as "" (use the default), so a
// later change of the default applies.
void otaSetUrl(const String &url){
  Preferences prefs;
  prefsLock(); prefs.begin(OTA_PREFS_NAMESPACE, false);
  prefs.putString(OTA_URL_KEY, isDefaultUrl(url) ? String() : url);
  prefs.end(); prefsUnlock();
}

const char * otaDefaultUrl(){
  return OTA_DEFAULT_URL;
}

const char * otaFirmwareFile(){
  return OTA_FIRMWARE_FILE;
}

// Base URL (folder) from the settings + this board's firmware file.
static String otaFirmwareUrl(){
  String base = otaGetUrl();
  if(base.length() == 0) return base;
  // The setting is a folder: make sure it ends with "/" before appending the
  // file names (firmware and .version).
  if(!base.endsWith("/")) base += "/";
  return base + OTA_FIRMWARE_FILE;
}

// <base URL>/<firmware file without .bin>.version
static String otaVersionUrl(){
  String url = otaFirmwareUrl();
  if(url.endsWith(".bin")) url.remove(url.length() - 4);
  return url + ".version";
}

// GETs a small text file, following redirects (e.g. GitHub "raw" links).
// Returns the HTTP status (200 = out holds the trimmed content) or a
// negative HTTPClient error.
static int fetchText(const String &url, String &out){
  HTTPClient http;
  WiFiClient plain;
  WiFiClientSecure secure;
  bool begun;
  if(url.startsWith("https://")){
    secure.setInsecure();
    begun = http.begin(secure, url);
  }
  else{
    begun = http.begin(plain, url);
  }
  if(!begun) return HTTPC_ERROR_CONNECTION_REFUSED;
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  int code = http.GET();
  if(code == HTTP_CODE_OK){
    out = http.getString();
    out.trim();
    if(out.length() == 0) code = HTTPC_ERROR_NO_HTTP_SERVER; // empty file
  }
  else if(code < 0){
    Serial.printf("OTA: %s\n", HTTPClient::errorToString(code).c_str());
  }
  http.end();
  return code;
}

// Compares dotted versions numerically ("1.10.0" > "1.9.2"): <0, 0 or >0.
// A pre-release suffix ("1.1.0-Alpha") counts as older than the same version
// without one ("1.1.0"), so a board on the alpha is offered the release.
static int compareVersions(const String &a, const String &b){
  int dashA = a.indexOf('-'), dashB = b.indexOf('-');
  String na = dashA < 0 ? a : a.substring(0, dashA);
  String nb = dashB < 0 ? b : b.substring(0, dashB);
  int ia = 0, ib = 0;
  while(ia < (int)na.length() || ib < (int)nb.length()){
    long va = 0, vb = 0;
    while(ia < (int)na.length() && na[ia] != '.') { if(isdigit((unsigned char)na[ia])) va = va * 10 + (na[ia] - '0'); ia++; }
    while(ib < (int)nb.length() && nb[ib] != '.') { if(isdigit((unsigned char)nb[ib])) vb = vb * 10 + (nb[ib] - '0'); ib++; }
    if(va != vb) return va < vb ? -1 : 1;
    ia++; ib++;
  }
  if((dashA < 0) != (dashB < 0)) return dashA < 0 ? 1 : -1;
  return 0;
}

static void otaTask(void *param){
  String url = otaFirmwareUrl();
  // The HTTPS pages (httpsProxy.hpp) pause meanwhile: two TLS sessions do not
  // fit in memory next to each other on the WT32-SC01.
  bool httpsWasRunning = httpsRunning() || httpsPausedForOta;
  httpsPausedForOta = false;
  httpsStop();

  if(!WiFi.isConnected()){
    setStatus("OTA: no WiFi");
  }
  else if(url.length() == 0){
    setStatus("OTA: no URL set");
  }
  else{
    setStatus("OTA: checking");
    String versionUrl = otaVersionUrl();
    String remoteVersion;
    Serial.printf("OTA: free heap %u, largest block %u\n", (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
    int versionCode = fetchText(versionUrl, remoteVersion);
    // No answer at all (connection or TLS failure): one more try.
    if(versionCode < 0 && !otaCancelRequested){
      vTaskDelay(pdMS_TO_TICKS(1000));
      versionCode = fetchText(versionUrl, remoteVersion);
    }
    bool knowsVersion = versionCode == HTTP_CODE_OK;
    if(knowsVersion){
      strlcpy(availableVersion, remoteVersion.c_str(), sizeof(availableVersion));
    }
    else if(versionCode > 0){
      // e.g. "unknown (HTTP 404)": the .version file is not at that URL.
      snprintf(availableVersion, sizeof(availableVersion), "unknown (HTTP %d)", versionCode);
    }
    else{
      strlcpy(availableVersion, "unknown (no answer)", sizeof(availableVersion));
    }
    Serial.printf("OTA: installed %s, available %s (%s)\n", FIRMWARE_VERSION, availableVersion, versionUrl.c_str());

    // The version file decides: without it nothing is downloaded, and only a
    // newer version is installed.
    if(!knowsVersion){
      // Says why: the server answered without the file (e.g. HTTP 404: wrong
      // folder, or a release still being published), or did not answer
      // (no internet, DNS, TLS or memory; the number is HTTPClient's error).
      char text[sizeof(otaStatus)];
      if(versionCode > 0) snprintf(text, sizeof(text), "OTA: no version (HTTP %d)", versionCode);
      else snprintf(text, sizeof(text), "OTA: no answer (%d)", versionCode);
      setStatus(text);
      goto finished;
    }
    {
      int comparison = compareVersions(remoteVersion, FIRMWARE_VERSION);
      if(comparison < 0){
        // Older on the server: never downgrade.
        setStatus("OTA: up to date");
        goto finished;
      }
      if(otaCancelRequested){
        setStatus("OTA: cancelled");
        goto finished;
      }
      // Newer version, or the same one (offered as a reinstall): nothing is
      // downloaded until the user confirms it.
      otaOfferReinstall = (comparison == 0);
      setStatus(otaOfferReinstall ? "OTA: up to date" : "OTA: new version");
    }
    otaAwaiting = true;
    for(uint32_t waited = 0;
        !otaConfirmRequested && !otaCancelRequested && waited < OTA_CONFIRM_TIMEOUT_MS;
        waited += OTA_WAIT_STEP_MS){
      vTaskDelay(pdMS_TO_TICKS(OTA_WAIT_STEP_MS));
    }
    otaAwaiting = false;
    if(!otaConfirmRequested || otaCancelRequested){
      // A declined reinstall keeps showing "up to date".
      if(otaCancelRequested) setStatus("OTA: cancelled");
      else if(!otaOfferReinstall) setStatus("OTA: not confirmed");
      goto finished;
    }

    setStatus("OTA: downloading");
    Serial.printf("OTA: downloading %s\n", url.c_str());
    // Nothing should heat while the firmware is being replaced.
    setMokaStatus(0);

    httpUpdate.rebootOnUpdate(true);
    httpUpdate.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    httpUpdate.onProgress([](int current, int total){
      // Cancel during the download: aborting the flash write makes the update
      // fail; only the inactive slot was written, so the running firmware
      // stays.
      if(otaCancelRequested && Update.isRunning()) Update.abort();
      int percent = total > 0 ? (int)(current * 100LL / total) : 0;
      otaPercent = percent;
      char text[sizeof(otaStatus)];
      snprintf(text, sizeof(text), "OTA: %d%%", percent);
      setStatus(text);
    });

    t_httpUpdate_return result;
    if(url.startsWith("https://")){
      // No certificate pinning: the server is trusted as configured.
      WiFiClientSecure client;
      client.setInsecure();
      result = httpUpdate.update(client, url, FIRMWARE_VERSION);
    }
    else{
      WiFiClient client;
      result = httpUpdate.update(client, url, FIRMWARE_VERSION);
    }

    // On success the board has already rebooted; only the other results
    // get here.
    if(otaCancelRequested){
      setStatus("OTA: cancelled");
    }
    else if(result == HTTP_UPDATE_NO_UPDATES){
      setStatus("OTA: up to date");
    }
    else{
      Serial.printf("OTA failed (%d): %s\n", httpUpdate.getLastError(),
                    httpUpdate.getLastErrorString().c_str());
      setStatus("OTA: failed");
    }
  }

finished:
  if(httpsWasRunning && WiFi.isConnected()) httpsStart();
  otaPercent = -1;
  otaRunning = false;
  // Show the result for a while; Cancel (or a cancel made earlier) closes it.
  for(uint32_t shown = 0; !otaCancelRequested && shown < OTA_RESULT_SHOW_MS; shown += OTA_WAIT_STEP_MS){
    vTaskDelay(pdMS_TO_TICKS(OTA_WAIT_STEP_MS));
  }
  if(!otaRunning) otaShowing = false;
  vTaskDelete(NULL);
}

void otaStartCheck(void){
  if(otaRunning) return;
  otaRunning = true;
  otaShowing = true;
  otaPercent = -1;
  otaAwaiting = false;
  otaOfferReinstall = false;
  otaConfirmRequested = false;
  otaCancelRequested = false;
  availableVersion[0] = '\0';
  otaFailShownUntil = 0;
  setStatus("OTA: starting");
  // Network work, next to the WiFi stack; HTTPS needs a large stack.
  bool started = xTaskCreatePinnedToCore(otaTask, "ota", 8192, NULL, 2, NULL, CORE_I2C) == pdPASS;
  if(!started && httpsRunning()){
    // Short of memory (the WT32-SC01 on WiFi): the HTTPS pages' task holds a
    // 12 KB stack and its buffers. The update task pauses them anyway, so do
    // it now and try again (httpsStop returns within about 300 ms).
    Serial.printf("OTA: no memory for the update task (free %u, largest block %u), pausing HTTPS\n",
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
    httpsStop();
    httpsPausedForOta = true;
    started = xTaskCreatePinnedToCore(otaTask, "ota", 8192, NULL, 2, NULL, CORE_I2C) == pdPASS;
  }
  if(!started){
    // No task to clear the flags later: show why, and let otaInProgress()
    // close the popup after a while.
    Serial.printf("OTA: could not start the update task (free %u, largest block %u)\n",
                  (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap());
    if(httpsPausedForOta){
      httpsPausedForOta = false;
      httpsStart();
    }
    setStatus("OTA: not enough memory");
    otaRunning = false;
    otaFailShownUntil = millis() + OTA_RESULT_SHOW_MS;
  }
}

bool otaInProgress(void){
  // A check that could not start: its message, until the time is up or Cancel.
  if(otaShowing && !otaRunning && otaFailShownUntil != 0 &&
     (otaCancelRequested || (int32_t)(millis() - otaFailShownUntil) >= 0)){
    otaFailShownUntil = 0;
    otaShowing = false;
  }
  return otaShowing;
}

const char * otaStatusText(void){
  return otaStatus;
}

int otaProgress(void){
  return otaPercent;
}

bool otaAwaitingConfirm(void){
  return otaAwaiting;
}

bool otaConfirmIsReinstall(void){
  return otaOfferReinstall;
}

void otaConfirm(void){
  if(otaAwaiting) otaConfirmRequested = true;
}

void otaCancel(void){
  if(otaShowing) otaCancelRequested = true;
}

const char * otaInstalledVersion(void){
  return FIRMWARE_VERSION;
}

const char * otaAvailableVersion(void){
  return availableVersion;
}

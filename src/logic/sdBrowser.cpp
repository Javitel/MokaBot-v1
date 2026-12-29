#include "sdBrowser.hpp"
#include <Arduino.h>
#include <WebServer.h>
#include <FS.h>
#include <time.h>
#include <vector>
#include <algorithm>
#include "logic/brewLog.hpp"
#include "devices/boardPins.hpp"

#if !defined(BOARD_SD_MMC) && !defined(BOARD_SD_SPI)
// No card slot (WT32-SC01: its flash is nearly full).
void sdBrowserRegister(WebServer *server) {}
void sdSerialCommand(const char *args) { Serial.println("SDERR,no card slot"); }
int sdBrewLogList(String &out) { out = "No card slot"; return 503; }
int sdBrewLogRead(const String &name, String &out) { out = "No card slot"; return 503; }
#else

// The page (data/files.html, gzip-compressed by gzip-pages.py).
extern const char files_html_start[] asm("_binary__pio_pages_files_html_gz_start");
extern const char files_html_end[] asm("_binary__pio_pages_files_html_gz_end");

#define BREWS_DIR      "/mokabot"
#define PATH_MAX_LEN   200
#define LIST_MAX       1000     // entries listed per folder
#define ZIP_MAX        2000     // files in one .zip
#define COPY_BUFFER    4096

static WebServer *web = nullptr;

// ---- Helpers ----------------------------------------------------------------

static void sendText(int code, const char *text) { web->send(code, "text/plain", text); }

// An absolute path without "..", "//" or a trailing "/" (except the root).
static bool cleanPath(String path, String &out) {
  if (path.length() == 0 || path.length() > PATH_MAX_LEN || path[0] != '/') return false;
  if (path.indexOf("..") >= 0 || path.indexOf("//") >= 0 || path.indexOf('\\') >= 0) return false;
  while (path.length() > 1 && path.endsWith("/")) path.remove(path.length() - 1);
  out = path;
  return true;
}

static String joinPath(const String &dir, const String &name) {
  return dir == "/" ? "/" + name : dir + "/" + name;
}

// The last part of a path (File::name() is already that on Arduino-ESP32 3.x;
// this keeps it so on older cores too).
static String baseName(const char *path) {
  const char *slash = strrchr(path, '/');
  return String(slash ? slash + 1 : path);
}

static void jsonString(String &out, const String &text) {
  out += '"';
  for (size_t k = 0; k < text.length(); k++) {
    char c = text[k];
    if (c == '"' || c == '\\') { out += '\\'; out += c; }
    else if ((uint8_t)c < 0x20) { char esc[8]; snprintf(esc, sizeof(esc), "\\u%04x", c); out += esc; }
    else out += c;
  }
  out += '"';
}

// Content-Disposition with a file name the header can carry.
static void sendDisposition(const char *kind, const String &name) {
  String safe;
  for (size_t k = 0; k < name.length(); k++) {
    char c = name[k];
    safe += (c == '"' || c == '\\' || (uint8_t)c < 0x20) ? '_' : c;
  }
  web->sendHeader("Content-Disposition", String(kind) + "; filename=\"" + safe + "\"");
}

static const char *viewType(const String &name) {
  String lower = name;
  lower.toLowerCase();
  if (lower.endsWith(".htm") || lower.endsWith(".html")) return "text/plain; charset=utf-8";   // never run as a page
  if (lower.endsWith(".json")) return "application/json";
  if (lower.endsWith(".png")) return "image/png";
  if (lower.endsWith(".jpg") || lower.endsWith(".jpeg")) return "image/jpeg";
  if (lower.endsWith(".bmp")) return "image/bmp";
  return "text/plain; charset=utf-8";
}

// Takes the card for this request; answers 503 when there is none.
static fs::FS *takeCard() {
  fs::FS *card = brewLogCardBegin();
  if (!card) sendText(503, "No SD card (insert a FAT32 card)");
  return card;
}

// ---- Page, listing, files ---------------------------------------------------

static void handlePage() {
  web->sendHeader("Content-Encoding", "gzip");
  web->send_P(200, "text/html", files_html_start, files_html_end - files_html_start);
}

static void handleList() {
  String path;
  if (!cleanPath(web->hasArg("path") ? web->arg("path") : String("/"), path)) { sendText(400, "Bad path"); return; }
  fs::FS *card = takeCard();
  if (!card) return;
  File dir = card->open(path);
  if (!dir || !dir.isDirectory()) {
    if (dir) dir.close();
    brewLogCardEnd();
    sendText(404, "No such folder");
    return;
  }
  String out;
  out.reserve(4096);
  out += "{\"path\":";
  jsonString(out, path);
  out += ",\"total\":";
  out += String((double)brewLogCardTotal(), 0);
  out += ",\"free\":";
  out += String((double)brewLogCardFree(), 0);
  out += ",\"current\":";
  jsonString(out, brewLogCurrentFile());
  out += ",\"entries\":[";
  int count = 0;
  for (File entry = dir.openNextFile(); entry && count < LIST_MAX; entry = dir.openNextFile(), count++) {
    if (count) out += ',';
    out += "{\"name\":";
    jsonString(out, baseName(entry.name()));
    out += entry.isDirectory() ? ",\"dir\":true,\"size\":0}" : ",\"dir\":false,\"size\":";
    if (!entry.isDirectory()) { out += String((unsigned long)entry.size()); out += '}'; }
    entry.close();
  }
  out += "]}";
  dir.close();
  brewLogCardEnd();
  web->send(200, "application/json", out);
}

static void handleFile() {
  String path;
  if (!cleanPath(web->arg("path"), path) || path == "/") { sendText(400, "Bad path"); return; }
  fs::FS *card = takeCard();
  if (!card) return;
  File file = card->open(path, FILE_READ);
  if (!file || file.isDirectory()) {
    if (file) file.close();
    brewLogCardEnd();
    sendText(404, "No such file");
    return;
  }
  String name = baseName(path.c_str());
  bool view = web->arg("view") == "1";
  sendDisposition(view ? "inline" : "attachment", name);
  web->sendHeader("Cache-Control", "no-store");
  web->streamFile(file, view ? String(viewType(name)) : String("application/octet-stream"));
  file.close();
  brewLogCardEnd();
}

// ---- .zip of a folder -------------------------------------------------------
// Stored (not compressed): the board sends the files as they are, with the
// CRC-32 and sizes worked out in a first pass so the whole length is known
// up front. Brew logs are small; a phone or PC unpacks it anyway.

static uint32_t crcTable[256];

static void crcInit() {
  if (crcTable[1]) return;
  for (uint32_t n = 0; n < 256; n++) {
    uint32_t c = n;
    for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320 ^ (c >> 1) : c >> 1;
    crcTable[n] = c;
  }
}

static uint32_t crcUpdate(uint32_t crc, const uint8_t *data, size_t length) {
  crc = ~crc;
  while (length--) crc = crcTable[(crc ^ *data++) & 0xFF] ^ (crc >> 8);
  return ~crc;
}

struct ZipEntry {
  String name;
  uint32_t size;
  uint32_t crc;
  uint16_t time, date;   // MS-DOS
  uint32_t offset;       // of its local header
};

static void put16(uint8_t *p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
static void put32(uint8_t *p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

static void dosTime(time_t t, uint16_t *time, uint16_t *date) {
  struct tm parts;
  if (t < 315532800 || !gmtime_r(&t, &parts)) { *time = 0; *date = (1 << 5) | 1; return; }   // before 1980: 1980-01-01
  *time = (parts.tm_hour << 11) | (parts.tm_min << 5) | (parts.tm_sec / 2);
  *date = ((parts.tm_year - 80) << 9) | ((parts.tm_mon + 1) << 5) | parts.tm_mday;
}

static void handleZip() {
  String path;
  if (!cleanPath(web->hasArg("path") ? web->arg("path") : String(BREWS_DIR), path)) { sendText(400, "Bad path"); return; }
  fs::FS *card = takeCard();
  if (!card) return;
  File dir = card->open(path);
  if (!dir || !dir.isDirectory()) {
    if (dir) dir.close();
    brewLogCardEnd();
    sendText(404, "No such folder");
    return;
  }
  uint8_t *buffer = (uint8_t *)malloc(COPY_BUFFER);
  if (!buffer) { dir.close(); brewLogCardEnd(); sendText(500, "Out of memory"); return; }
  crcInit();

  // Pass 1: names, sizes, CRCs. The brew log waits meanwhile, so nothing changes.
  std::vector<ZipEntry> entries;
  uint32_t offset = 0;
  for (File file = dir.openNextFile(); file && entries.size() < ZIP_MAX; file = dir.openNextFile()) {
    if (!file.isDirectory()) {
      ZipEntry entry;
      entry.name = baseName(file.name());
      entry.size = file.size();
      entry.crc = 0;
      size_t n;
      while ((n = file.read(buffer, COPY_BUFFER)) > 0) entry.crc = crcUpdate(entry.crc, buffer, n);
      dosTime(file.getLastWrite(), &entry.time, &entry.date);
      entry.offset = offset;
      offset += 30 + entry.name.length() + entry.size;
      entries.push_back(entry);
    }
    file.close();
  }
  dir.close();
  uint32_t centralSize = 0;
  for (const ZipEntry &entry : entries) centralSize += 46 + entry.name.length();
  uint32_t total = offset + centralSize + 22;

  String zipName = path == "/" ? String("sdcard") : baseName(path.c_str());
  if (path == BREWS_DIR) zipName = "mokabot-brews";
  sendDisposition("attachment", zipName + ".zip");
  web->setContentLength(total);
  web->send(200, "application/zip", "");

  // Pass 2: each local header and file.
  uint8_t header[46];
  for (const ZipEntry &entry : entries) {
    memset(header, 0, 30);
    put32(header, 0x04034b50);
    put16(header + 4, 20);              // version needed
    put16(header + 6, 0x0800);          // UTF-8 names
    put16(header + 10, entry.time);
    put16(header + 12, entry.date);
    put32(header + 14, entry.crc);
    put32(header + 18, entry.size);
    put32(header + 22, entry.size);
    put16(header + 26, entry.name.length());
    web->sendContent((const char *)header, 30);
    web->sendContent(entry.name.c_str(), entry.name.length());
    File file = card->open(joinPath(path, entry.name), FILE_READ);
    uint32_t sent = 0;
    if (file) {
      size_t n;
      while (sent < entry.size && (n = file.read(buffer, min((uint32_t)COPY_BUFFER, entry.size - sent))) > 0) {
        web->sendContent((const char *)buffer, n);
        sent += n;
      }
      file.close();
    }
    // Keep the announced length even if the file could not be read again.
    memset(buffer, 0, COPY_BUFFER);
    while (sent < entry.size) {
      uint32_t n = min((uint32_t)COPY_BUFFER, entry.size - sent);
      web->sendContent((const char *)buffer, n);
      sent += n;
    }
  }
  // Central directory and its end.
  for (const ZipEntry &entry : entries) {
    memset(header, 0, 46);
    put32(header, 0x02014b50);
    put16(header + 4, 20);              // made by
    put16(header + 6, 20);              // needed
    put16(header + 8, 0x0800);
    put16(header + 12, entry.time);
    put16(header + 14, entry.date);
    put32(header + 16, entry.crc);
    put32(header + 20, entry.size);
    put32(header + 24, entry.size);
    put16(header + 28, entry.name.length());
    put32(header + 42, entry.offset);
    web->sendContent((const char *)header, 46);
    web->sendContent(entry.name.c_str(), entry.name.length());
  }
  memset(header, 0, 22);
  put32(header, 0x06054b50);
  put16(header + 8, entries.size());
  put16(header + 10, entries.size());
  put32(header + 12, centralSize);
  put32(header + 16, offset);
  web->sendContent((const char *)header, 22);
  free(buffer);
  brewLogCardEnd();
}

// ---- Changes ----------------------------------------------------------------

static void handleDelete() {
  String path;
  if (!cleanPath(web->arg("path"), path) || path == "/") { sendText(400, "Bad path"); return; }
  fs::FS *card = takeCard();
  if (!card) return;
  if (path == brewLogCurrentFile()) {
    brewLogCardEnd();
    sendText(409, "This brew is still being saved");
    return;
  }
  File file = card->open(path);
  if (!file) { brewLogCardEnd(); sendText(404, "Not found"); return; }
  bool isDir = file.isDirectory();
  file.close();
  bool ok = isDir ? card->rmdir(path) : card->remove(path);
  brewLogCardEnd();
  if (ok) sendText(200, "Deleted");
  else sendText(500, isDir ? "Could not delete the folder (it must be empty)" : "Could not delete the file");
}

static void handleMkdir() {
  String path;
  if (!cleanPath(web->arg("path"), path) || path == "/") { sendText(400, "Bad path"); return; }
  fs::FS *card = takeCard();
  if (!card) return;
  bool ok = !card->exists(path) && card->mkdir(path);
  brewLogCardEnd();
  if (ok) sendText(200, "Created");
  else sendText(500, "Could not create the folder (it may exist already)");
}

static void handlePurge() {
  fs::FS *card = takeCard();
  if (!card) return;
  String current = brewLogCurrentFile();
  int deleted = 0, failed = 0;
  File dir = card->open(BREWS_DIR);
  if (dir && dir.isDirectory()) {
    std::vector<String> names;
    for (File file = dir.openNextFile(); file; file = dir.openNextFile()) {
      String name = baseName(file.name());
      if (!file.isDirectory() && name.startsWith("brew-") && name.endsWith(".log")) names.push_back(name);
      file.close();
    }
    for (const String &name : names) {
      String path = joinPath(BREWS_DIR, name);
      if (path == current) continue;
      if (card->remove(path)) deleted++;
      else failed++;
    }
  }
  if (dir) dir.close();
  brewLogCardEnd();
  String out = "{\"deleted\":" + String(deleted) + ",\"failed\":" + String(failed) +
               ",\"kept\":" + String(current.length() ? 1 : 0) + "}";
  web->send(failed ? 500 : 200, "application/json", out);
}

// ---- Saved brews for the brew page (apiHandle) -------------------------------

static bool isBrewLogName(const String &name) {
  if (name.length() > 40 || !name.startsWith("brew-") || !name.endsWith(".log")) return false;
  for (size_t k = 0; k < name.length(); k++) {
    char c = name[k];
    if (!isalnum((unsigned char)c) && c != '-' && c != '.') return false;
  }
  return name.indexOf("..") < 0;
}

int sdBrewLogList(String &out) {
  fs::FS *card = brewLogCardBegin();
  if (!card) { out = "No SD card (insert a FAT32 card)"; return 503; }
  std::vector<std::pair<String, size_t>> logs;
  File dir = card->open(BREWS_DIR);
  if (dir && dir.isDirectory()) {
    for (File file = dir.openNextFile(); file && logs.size() < LIST_MAX; file = dir.openNextFile()) {
      String name = baseName(file.name());
      if (!file.isDirectory() && isBrewLogName(name)) logs.push_back({name, file.size()});
      file.close();
    }
  }
  if (dir) dir.close();
  String current = baseName(brewLogCurrentFile());
  brewLogCardEnd();
  // Newest first: the numbers have four digits, so the names sort as numbers.
  std::sort(logs.begin(), logs.end(), [](const std::pair<String, size_t> &a, const std::pair<String, size_t> &b) {
    return a.first > b.first;
  });
  out = "";
  out.reserve(48 + logs.size() * 44);
  out += "{\"current\":";
  jsonString(out, current);
  out += ",\"logs\":[";
  for (size_t k = 0; k < logs.size(); k++) {
    if (k) out += ',';
    out += "{\"name\":";
    jsonString(out, logs[k].first);
    out += ",\"size\":";
    out += String((unsigned long)logs[k].second);
    out += '}';
  }
  out += "]}";
  return 200;
}

int sdBrewLogRead(const String &name, String &out) {
  if (!isBrewLogName(name)) { out = "Not a brew log"; return 400; }
  fs::FS *card = brewLogCardBegin();
  if (!card) { out = "No SD card (insert a FAT32 card)"; return 503; }
  File file = card->open(joinPath(BREWS_DIR, name));
  if (!file || file.isDirectory()) {
    if (file) file.close();
    brewLogCardEnd();
    out = "No such brew";
    return 404;
  }
  size_t size = file.size();
  if (size > BREW_LOG_READ_MAX) {
    file.close();
    brewLogCardEnd();
    out = "Too large for the app: copy it from the Files page or the card";
    return 413;
  }
  out = "";
  if (!out.reserve(size)) {
    file.close();
    brewLogCardEnd();
    out = "Out of memory";
    return 500;
  }
  char buffer[1024];
  while (true) {
    int length = file.read((uint8_t *)buffer, sizeof(buffer));
    if (length <= 0) break;
    out.concat(buffer, length);
  }
  file.close();
  brewLogCardEnd();
  return 200;
}

// Upload: the card is taken at the first file and given back when the
// request ends (or is aborted).
static fs::FS *uploadCard = nullptr;
static File uploadFile;
static String uploadError;
static int uploadCount = 0;

static void uploadRelease() {
  if (uploadFile) uploadFile.close();
  if (uploadCard) { brewLogCardEnd(); uploadCard = nullptr; }
}

static void handleUploadData() {
  HTTPUpload &upload = web->upload();
  if (upload.status == UPLOAD_FILE_START) {
    if (uploadError.length()) return;   // an earlier file of this request failed
    String dir;
    if (!cleanPath(web->hasArg("dir") ? web->arg("dir") : String("/"), dir)) { uploadError = "Bad folder"; return; }
    String name = baseName(upload.filename.c_str());
    if (name.length() == 0 || name == "." || name == "..") { uploadError = "Bad file name"; return; }
    if (!uploadCard) {
      uploadCard = brewLogCardBegin();
      if (!uploadCard) { uploadError = "No SD card"; return; }
    }
    String path = joinPath(dir, name);
    if (path == brewLogCurrentFile()) { uploadError = "This brew is still being saved"; return; }
    uploadFile = uploadCard->open(path, FILE_WRITE);
    if (!uploadFile) uploadError = "Could not write " + path;
  }
  else if (upload.status == UPLOAD_FILE_WRITE) {
    if (uploadFile && uploadFile.write(upload.buf, upload.currentSize) != upload.currentSize) {
      uploadError = "Write failed (card full?)";
      uploadFile.close();
    }
  }
  else if (upload.status == UPLOAD_FILE_END) {
    if (uploadFile) { uploadFile.close(); uploadCount++; }
  }
  else if (upload.status == UPLOAD_FILE_ABORTED) {
    // The connection dropped: no answer goes out, so start the next request clean.
    uploadRelease();
    uploadError = "";
    uploadCount = 0;
  }
}

static void handleUploadDone() {
  uploadRelease();
  int count = uploadCount;
  uploadCount = 0;
  if (uploadError.length()) {
    sendText(uploadError == "No SD card" ? 503 : 500, uploadError.c_str());
    uploadError = "";
  }
  else sendText(200, (String(count) + (count == 1 ? " file uploaded" : " files uploaded")).c_str());
}

void sdBrowserRegister(WebServer *server) {
  if (!brewLogHasSlot()) return;
  web = server;
  server->on("/files", HTTP_GET, handlePage);
  server->on("/sd/list", HTTP_GET, handleList);
  server->on("/sd/file", HTTP_GET, handleFile);
  server->on("/sd/zip", HTTP_GET, handleZip);
  server->on("/sd/upload", HTTP_POST, handleUploadDone, handleUploadData);
  server->on("/sd/delete", HTTP_POST, handleDelete);
  server->on("/sd/mkdir", HTTP_POST, handleMkdir);
  server->on("/sd/purge", HTTP_POST, handlePurge);
}

// ---- Serial -----------------------------------------------------------------

#define SERIAL_CHUNK 96

void sdSerialCommand(const char *args) {
  while (*args == ' ') args++;
  bool list = strncmp(args, "ls", 2) == 0 && (args[2] == 0 || args[2] == ' ');
  bool get = strncmp(args, "get ", 4) == 0;
  if (!list && !get) { Serial.println("SDERR,use: sd ls [/dir] | sd get /file"); return; }
  const char *arg = args + (list ? 2 : 4);
  while (*arg == ' ') arg++;
  String path;
  if (!cleanPath(*arg ? String(arg) : String("/"), path)) { Serial.println("SDERR,bad path"); return; }
  fs::FS *card = brewLogCardBegin();
  if (!card) { Serial.println("SDERR,no SD card"); return; }
  File file = card->open(path, FILE_READ);
  if (!file) {
    brewLogCardEnd();
    Serial.printf("SDERR,not found: %s\n", path.c_str());
    return;
  }
  if (list) {
    if (!file.isDirectory()) { file.close(); brewLogCardEnd(); Serial.println("SDERR,not a folder"); return; }
    int count = 0;
    for (File entry = file.openNextFile(); entry; entry = file.openNextFile(), count++) {
      Serial.printf("SDLS,%s,%c,%lu,%s\n", path.c_str(), entry.isDirectory() ? 'd' : 'f',
                    (unsigned long)entry.size(), baseName(entry.name()).c_str());
      entry.close();
    }
    Serial.printf("SDLS,END,%d\n", count);
  }
  else {
    if (file.isDirectory()) { file.close(); brewLogCardEnd(); Serial.println("SDERR,a folder"); return; }
    crcInit();
    uint32_t size = file.size(), offset = 0, crc = 0;
    Serial.printf("SDGET,BEGIN,%s,%lu\n", path.c_str(), (unsigned long)size);
    uint8_t data[SERIAL_CHUNK];
    char line[24 + 2 * SERIAL_CHUNK];
    static const char HEX_DIGITS[] = "0123456789abcdef";
    size_t n;
    while ((n = file.read(data, sizeof(data))) > 0) {
      int at = snprintf(line, sizeof(line), "SDGET,%lu,", (unsigned long)offset);
      for (size_t k = 0; k < n; k++) {
        line[at++] = HEX_DIGITS[data[k] >> 4];
        line[at++] = HEX_DIGITS[data[k] & 0x0F];
      }
      line[at++] = '\n';
      Serial.write((const uint8_t *)line, at);
      crc = crcUpdate(crc, data, n);
      offset += n;
    }
    Serial.printf("SDGET,END,%lu,%08lx\n", (unsigned long)offset, (unsigned long)crc);
  }
  file.close();
  brewLogCardEnd();
}

#endif // BOARD_SD_MMC || BOARD_SD_SPI

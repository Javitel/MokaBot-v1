#if defined(MOKA_DOOM)

// DOOM easter egg (unreleased games build only): swipe up on the main screen.
// The engine is doomgeneric (lib/doomgeneric, GPL-2.0); the game data is the
// player's own DOOM1.WAD (or DOOM.WAD / DOOM2.WAD / FREEDOOM1.WAD) in the SD
// card's root folder, never part of the firmware.
//
// Screen: DOOM's 320x200 picture stretched x1.5 to 480x300, with the controls
// drawn over it, half transparent: d-pad (walk forward / back, turn) on the
// left, FIRE and USE on the right, MENU, MAP and WEAPON at the top. Swipe up
// on the picture (away from the controls) to leave: the board restarts into
// MokaBot. The moka stays OFF while playing.

#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <Arduino_GFX_Library.h>
#include "doom.hpp"
#include "devices/canvasDisplay.hpp"
#include "devices/touchInput.hpp"
#include "devices/beep.hpp"
#include "logic/moka.hpp"
#include "logic/brewLog.hpp"
#include "logic/bleLink.hpp"
#include "taskCores.hpp"
#include "ui/ui.h"
#include "doomkeys.h"   // key codes only (defines)
// DOOM's own headers are not included: its "boolean" type clashes with
// Arduino's. Only what this file uses, declared as the engine defines it.
extern "C" {
void doomgeneric_Create(int argc, char **argv);
void doomgeneric_Tick();
void doom_psram_init(void);
extern uint8_t *I_VideoBuffer;        // i_video.c: the 320x200 8-bit frame
struct color { uint32_t b : 8; uint32_t g : 8; uint32_t r : 8; uint32_t a : 8; };
extern struct color colors[256];      // i_video.c: the current palette
}
#define SCREENWIDTH   320
#define SCREENHEIGHT  200

extern SemaphoreHandle_t lvglMutex;   // main.cpp

#define SD_CS    10
#define SD_MOSI  11
#define SD_SCK   12
#define SD_MISO  13
#define SD_HZ    20000000

#define VIEW_Y   10          // the stretched picture: rows 10-309
#define VIEW_H   300
#define SRC_W    SCREENWIDTH
#define SRC_H    SCREENHEIGHT

// Controls (screen coordinates)
#define DPAD_X      82
#define DPAD_Y      200
#define DPAD_ARM_W  50
#define DPAD_ARM_L  78
#define DPAD_REACH  118
#define DPAD_DEAD   14
#define FIRE_X      404
#define FIRE_Y      218
#define FIRE_R      46
#define USE_X       440
#define USE_Y       118
#define USE_R       30
#define TOP_Y       16
#define TOP_H       34
#define MENU_X      6
#define MENU_W      72
#define MAP_X       84
#define MAP_W       60
#define WEAPON_X    330
#define WEAPON_W    84
#define EXIT_SWIPE  80

enum {
  ID_UP = 1, ID_DOWN, ID_LEFT, ID_RIGHT, ID_CENTRE, ID_FIRE, ID_USE, ID_MENU, ID_MAP, ID_WEAPON,
  ID_OUTLINE = 14, ID_LABEL = 15,
};

// Actions (bits), each pressing one or more DOOM keys.
enum {
  ACT_UP = 1 << 0, ACT_DOWN = 1 << 1, ACT_LEFT = 1 << 2, ACT_RIGHT = 1 << 3, ACT_FIRE = 1 << 4,
  ACT_USE = 1 << 5, ACT_MENU = 1 << 6, ACT_MAP = 1 << 7, ACT_WEAPON = 1 << 8,
};

static Arduino_GFX *gfx = nullptr;
static SPIClass sdSpi(HSPI);
static volatile bool running = false;

static uint8_t *overlay = nullptr;             // screenWidth x VIEW_H ids, column by column
static uint8_t columnHasOverlay[screenWidth];
static uint16_t idColours[16];
static uint8_t idModes[16];
static uint32_t buttonRgb = 0x404040;

static uint8_t *snapshot = nullptr;            // the frame being shown (8-bit)
static uint16_t palette565[256];
static TaskHandle_t displayTaskHandle = nullptr;
static volatile bool displayBusy = false;
static volatile uint16_t displayActions = 0;   // controls shown lit

static uint16_t rgb565(uint32_t rgb) {
  return ((rgb >> 8) & 0xF800) | ((rgb >> 5) & 0x07E0) | ((rgb >> 3) & 0x001F);
}

static uint32_t mixRgb(uint32_t a, uint32_t b, float f) {
  uint32_t out = 0;
  for (int shift = 0; shift <= 16; shift += 8) {
    float ca = (a >> shift) & 0xFF, cb = (b >> shift) & 0xFF;
    out |= ((uint32_t)(ca + (cb - ca) * f + 0.5f) & 0xFF) << shift;
  }
  return out;
}

static void centredText(Arduino_GFX *on, const char *text, int16_t cx, int16_t cy, uint8_t size, uint16_t colour) {
  int16_t bx, by;
  uint16_t w, h;
  on->setTextSize(size);
  on->getTextBounds(text, 0, 0, &bx, &by, &w, &h);
  on->setTextColor(colour);
  on->setCursor(cx - w / 2, cy - h / 2);
  on->print(text);
}

// ---- Messages / leaving ----------------------------------------------------

static void message(const char *title, const char *detail) {
  while (displayBusy) vTaskDelay(1);
  gfx->fillScreen(0);
  centredText(gfx, title, 240, 130, 2, 0xFFFF);
  if (detail) centredText(gfx, detail, 240, 170, 1, 0x8410);
  centredText(gfx, "Tap to go back to MokaBot", 240, 280, 1, 0x8410);
  gfx->flush();
}

static void leave() {
  while (displayBusy) vTaskDelay(1);
  gfx->fillScreen(0);
  centredText(gfx, "Back to MokaBot...", 240, 160, 2, 0xFFFF);
  gfx->flush();
  delay(300);
  ESP.restart();
}

static void waitTapThenLeave() {
  int16_t x[2], y[2];
  bool down = false;
  while (true) {
    int count = displayReadTouchPoints(x, y, 2);
    if (count > 0) down = true;
    else if (count == 0 && down) leave();
    if (getMokaStatus() != 0) setMokaStatus(0);
    vTaskDelay(pdMS_TO_TICKS(20));
  }
}

// ---- Controls --------------------------------------------------------------

static bool buildOverlay() {
  overlay = (uint8_t *)ps_malloc((size_t)screenWidth * VIEW_H);
  if (!overlay) return false;
  Arduino_Canvas *mask = new Arduino_Canvas(screenWidth, VIEW_H, nullptr);
  if (!mask->begin(GFX_SKIP_OUTPUT_BEGIN)) { delete mask; return false; }
  mask->fillScreen(0);
  const int16_t oy = -VIEW_Y;
  const int16_t half = DPAD_ARM_W / 2, len = DPAD_ARM_L - half;
  struct Arm { uint8_t id; int16_t x, y, w, h; } arms[4] = {
    { ID_UP,    (int16_t)(DPAD_X - half), (int16_t)(DPAD_Y - DPAD_ARM_L), DPAD_ARM_W, (int16_t)(len + 4) },
    { ID_DOWN,  (int16_t)(DPAD_X - half), (int16_t)(DPAD_Y + half - 4),   DPAD_ARM_W, (int16_t)(len + 4) },
    { ID_LEFT,  (int16_t)(DPAD_X - DPAD_ARM_L), (int16_t)(DPAD_Y - half), (int16_t)(len + 4), DPAD_ARM_W },
    { ID_RIGHT, (int16_t)(DPAD_X + half - 4),   (int16_t)(DPAD_Y - half), (int16_t)(len + 4), DPAD_ARM_W },
  };
  for (const Arm &arm : arms) {
    mask->fillRoundRect(arm.x, arm.y + oy, arm.w, arm.h, 8, arm.id);
    mask->drawRoundRect(arm.x, arm.y + oy, arm.w, arm.h, 8, ID_OUTLINE);
  }
  mask->fillRect(DPAD_X - half + 1, DPAD_Y - half + 1 + oy, DPAD_ARM_W - 2, DPAD_ARM_W - 2, ID_CENTRE);

  mask->fillCircle(FIRE_X, FIRE_Y + oy, FIRE_R, ID_FIRE);
  mask->drawCircle(FIRE_X, FIRE_Y + oy, FIRE_R, ID_OUTLINE);
  centredText(mask, "FIRE", FIRE_X, FIRE_Y + oy, 2, ID_LABEL);
  mask->fillCircle(USE_X, USE_Y + oy, USE_R, ID_USE);
  mask->drawCircle(USE_X, USE_Y + oy, USE_R, ID_OUTLINE);
  centredText(mask, "USE", USE_X, USE_Y + oy, 1, ID_LABEL);

  struct Small { uint8_t id; int16_t x, w; const char *text; } smalls[3] = {
    { ID_MENU, MENU_X, MENU_W, "MENU" }, { ID_MAP, MAP_X, MAP_W, "MAP" }, { ID_WEAPON, WEAPON_X, WEAPON_W, "WEAPON" },
  };
  for (const Small &small : smalls) {
    mask->fillRoundRect(small.x, TOP_Y + oy, small.w, TOP_H, 8, small.id);
    mask->drawRoundRect(small.x, TOP_Y + oy, small.w, TOP_H, 8, ID_OUTLINE);
    centredText(mask, small.text, small.x + small.w / 2, TOP_Y + TOP_H / 2 + oy, 1, ID_LABEL);
  }

  const uint16_t *pixels = mask->getFramebuffer();
  for (int16_t x = 0; x < screenWidth; x++) {
    columnHasOverlay[x] = 0;
    for (int16_t y = 0; y < VIEW_H; y++) {
      uint8_t id = pixels[(int32_t)y * screenWidth + x] & 0x0F;
      overlay[(int32_t)x * VIEW_H + y] = id;
      if (id) columnHasOverlay[x] = 1;
    }
  }
  delete mask;
  return true;
}

static void buildIdColours(uint16_t actions) {
  static const struct { uint8_t id; uint16_t action; } bodies[] = {
    { ID_UP, ACT_UP }, { ID_DOWN, ACT_DOWN }, { ID_LEFT, ACT_LEFT }, { ID_RIGHT, ACT_RIGHT }, { ID_CENTRE, 0 },
    { ID_FIRE, ACT_FIRE }, { ID_USE, ACT_USE }, { ID_MENU, ACT_MENU }, { ID_MAP, ACT_MAP }, { ID_WEAPON, ACT_WEAPON },
  };
  uint16_t normal = rgb565(buttonRgb), lit = rgb565(mixRgb(buttonRgb, 0xFFFFFF, 0.5f));
  for (const auto &body : bodies) {
    idColours[body.id] = (actions & body.action) ? lit : normal;
    idModes[body.id] = 1;
  }
  idModes[ID_OUTLINE] = 2;
  idColours[ID_LABEL] = 0xFFFF;
  idModes[ID_LABEL] = 0;
}

static bool near(int16_t x, int16_t y, int16_t cx, int16_t cy, int16_t r) {
  int dx = x - cx, dy = y - cy;
  return dx * dx + dy * dy <= r * r;
}

static bool inRect(int16_t x, int16_t y, int16_t rx, int16_t ry, int16_t rw, int16_t rh) {
  return x >= rx && x < rx + rw && y >= ry && y < ry + rh;
}

static uint16_t actionsAt(int16_t x, int16_t y) {
  uint16_t actions = 0;
  int dx = x - DPAD_X, dy = y - DPAD_Y;
  if (near(x, y, DPAD_X, DPAD_Y, DPAD_REACH) && !near(x, y, DPAD_X, DPAD_Y, DPAD_DEAD)) {
    if (abs(dx) * 5 >= abs(dy) * 2) actions |= dx > 0 ? ACT_RIGHT : ACT_LEFT;
    if (abs(dy) * 5 >= abs(dx) * 2) actions |= dy > 0 ? ACT_DOWN : ACT_UP;
  }
  if (near(x, y, FIRE_X, FIRE_Y, FIRE_R + 10)) actions |= ACT_FIRE;
  if (near(x, y, USE_X, USE_Y, USE_R + 10)) actions |= ACT_USE;
  if (inRect(x, y, MENU_X, TOP_Y, MENU_W, TOP_H)) actions |= ACT_MENU;
  if (inRect(x, y, MAP_X, TOP_Y, MAP_W, TOP_H)) actions |= ACT_MAP;
  if (inRect(x, y, WEAPON_X, TOP_Y, WEAPON_W, TOP_H)) actions |= ACT_WEAPON;
  return actions;
}

// ---- Keys for DOOM (DG_GetKey) ----------------------------------------------

#define KEY_QUEUE 32
static struct { uint8_t pressed; uint8_t key; } keyQueue[KEY_QUEUE];
static volatile int keyHead = 0, keyTail = 0;

static void queueKey(bool pressed, uint8_t key) {
  int next = (keyHead + 1) % KEY_QUEUE;
  if (next == keyTail) return;   // full: dropped
  keyQueue[keyHead].pressed = pressed;
  keyQueue[keyHead].key = key;
  keyHead = next;
}

static uint16_t heldActions = 0;
static uint8_t weaponKey = 0;   // number key held by WEAPON
static int weaponIndex = 0;

// Turns the touched controls into key presses and releases.
static void updateKeys(uint16_t actions) {
  static const struct { uint16_t action; uint8_t keys[2]; } map[] = {
    { ACT_UP, { KEY_UPARROW, 0 } }, { ACT_DOWN, { KEY_DOWNARROW, 0 } },
    { ACT_LEFT, { KEY_LEFTARROW, 0 } }, { ACT_RIGHT, { KEY_RIGHTARROW, 0 } },
    // FIRE also confirms in the menus (Enter), USE also answers "y".
    { ACT_FIRE, { KEY_FIRE, KEY_ENTER } }, { ACT_USE, { KEY_USE, 'y' } },
    { ACT_MENU, { KEY_ESCAPE, 0 } }, { ACT_MAP, { KEY_TAB, 0 } },
  };
  uint16_t changed = actions ^ heldActions;
  for (const auto &entry : map) {
    if (!(changed & entry.action)) continue;
    bool pressed = actions & entry.action;
    for (uint8_t key : entry.keys) if (key) queueKey(pressed, key);
    if (pressed) beep();
  }
  if (changed & ACT_WEAPON) {
    if (actions & ACT_WEAPON) {
      // Next weapon: 2..7 then 1 (the game ignores weapons not owned yet).
      weaponIndex = (weaponIndex + 1) % 7;
      weaponKey = '1' + (weaponIndex + 1) % 7;
      queueKey(true, weaponKey);
      beep();
    }
    else if (weaponKey) { queueKey(false, weaponKey); weaponKey = 0; }
  }
  heldActions = actions;
}

extern "C" int DG_GetKey(int *pressed, unsigned char *key) {
  if (keyTail == keyHead) return 0;
  *pressed = keyQueue[keyTail].pressed;
  *key = keyQueue[keyTail].key;
  keyTail = (keyTail + 1) % KEY_QUEUE;
  return 1;
}

// ---- Touch and exit ---------------------------------------------------------

static int16_t touchX[2], touchY[2];
static int touchCount = 0;
static bool swipe = false;
static int16_t swipeStartY = 0;

static void pollInput() {
  int count = gameReadTouchPoints(touchX, touchY, 2);
  if (count >= 0) touchCount = count;
  uint16_t actions = 0;
  for (int k = 0; k < touchCount; k++) actions |= actionsAt(touchX[k], touchY[k]);
  updateKeys(actions);
  // Swipe up on the picture, away from every control: leave.
  if (touchCount == 1 && actionsAt(touchX[0], touchY[0]) == 0 && !near(touchX[0], touchY[0], DPAD_X, DPAD_Y, DPAD_REACH)) {
    if (!swipe) { swipe = true; swipeStartY = touchY[0]; }
    else if (swipeStartY - touchY[0] > EXIT_SWIPE) leave();
  }
  else if (touchCount == 0) swipe = false;
  if (getMokaStatus() != 0) setMokaStatus(0);   // nothing heats while playing
}

// ---- Frames ----------------------------------------------------------------

static uint32_t framesDrawn = 0, framesShown = 0;

static void displayTask(void *param) {
  uint16_t shownActions = 0xFFFF;
  while (true) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    uint16_t actions = displayActions;
    if (actions != shownActions) { buildIdColours(actions); shownActions = actions; }
    displayBlitIndexed(snapshot, SRC_W, SRC_H, palette565, VIEW_Y, VIEW_H, overlay, columnHasOverlay,
                       idColours, idModes);
    gfx->flush();
    framesShown++;
    displayBusy = false;
  }
}

extern "C" void DG_DrawFrame() {
  framesDrawn++;
  // Input between frames too: DOOM only asks for keys once per tic.
  pollInput();
  if (displayBusy || !I_VideoBuffer) return;   // still sending the previous one
  // Rearranged column by column for the screen copy, in 16 x 16 blocks so
  // reads and writes stay in the cache (a column-wise read of DOOM's
  // row-by-row frame missed the PSRAM cache on every pixel: 11 frames/s).
  for (int by = 0; by < SRC_H; by += 16) {
    for (int bx = 0; bx < SRC_W; bx += 16) {
      for (int x = bx; x < bx + 16 && x < SRC_W; x++) {
        uint8_t *out = snapshot + x * SRC_H + by;
        const uint8_t *in = I_VideoBuffer + by * SRC_W + x;
        for (int y = by; y < by + 16 && y < SRC_H; y++, in += SRC_W) *out++ = *in;
      }
    }
  }
  for (int k = 0; k < 256; k++) {
    palette565[k] = ((colors[k].r & 0xF8) << 8) | ((colors[k].g & 0xFC) << 3) | (colors[k].b >> 3);
  }
  displayActions = heldActions;
  displayBusy = true;
  xTaskNotifyGive(displayTaskHandle);
}

extern "C" void DG_Init() {}
extern "C" void DG_SleepMs(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms ? ms : 1)); }
extern "C" uint32_t DG_GetTicksMs() { return millis(); }
extern "C" void DG_SetWindowTitle(const char *title) {}

// ---- Start -----------------------------------------------------------------

static const char *const WADS[] = { "/doom1.wad", "/doom.wad", "/doom2.wad", "/freedoom1.wad", "/freedoom2.wad", nullptr };

static void doomTask(void *param) {
  setMokaStatus(0);
  // LVGL never draws again: the board restarts when the player leaves.
  xSemaphoreTake(lvglMutex, portMAX_DELAY);
  gfx = displayGameBegin();
  // DOOM needs the memory: no Bluetooth or WiFi while it runs.
  bleStop();
  WiFi.mode(WIFI_OFF);
  buttonRgb = ui_get_button_color() & 0xFFFFFF;
  Serial.printf("DOOM: PSRAM %u KB free, internal %u KB free\n", (unsigned)(ESP.getFreePsram() / 1024),
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));

  gfx->fillScreen(0);
  centredText(gfx, "Loading DOOM...", 240, 160, 2, 0xFFFF);
  gfx->flush();

  brewLogReleaseCard();   // the brew log may have the card mounted
  sdSpi.begin(SD_SCK, SD_MISO, SD_MOSI, SD_CS);
  if (!SD.begin(SD_CS, sdSpi, SD_HZ, "/sd")) {
    message("No SD card", "Insert a FAT32 card with DOOM1.WAD in its main folder.");
    waitTapThenLeave();
  }
  static char wadPath[48] = "";
  for (int k = 0; WADS[k]; k++) {
    if (SD.exists(WADS[k])) { snprintf(wadPath, sizeof(wadPath), "/sd%s", WADS[k]); break; }
  }
  if (!wadPath[0]) {
    message("No DOOM data found", "Put DOOM1.WAD (or DOOM.WAD, DOOM2.WAD, FREEDOOM1.WAD) in the main folder of the SD card.");
    waitTapThenLeave();
  }
  Serial.printf("DOOM: %s\n", wadPath);

  snapshot = (uint8_t *)ps_malloc(SRC_W * SRC_H);
  if (!snapshot || !buildOverlay()) {
    message("Not enough memory", nullptr);
    waitTapThenLeave();
  }
  buildIdColours(0);
  gfx->fillScreen(0);
  gfx->flush();
  xTaskCreatePinnedToCore(displayTask, "doomdisplay", 4096, NULL, 3, &displayTaskHandle, 0);

  doom_psram_init();
  static char arg0[] = "doom", arg1[] = "-iwad";
  static char *argv[] = { arg0, arg1, wadPath, nullptr };
  doomgeneric_Create(3, argv);
  Serial.printf("DOOM: running; PSRAM %u KB free, internal %u KB free\n", (unsigned)(ESP.getFreePsram() / 1024),
                (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));

  uint32_t statStart = millis();
  while (true) {
    doomgeneric_Tick();
    if (millis() - statStart >= 5000) {
      float seconds = (millis() - statStart) / 1000.0f;
      Serial.printf("DOOM: %.1f frames/s drawn, %.1f shown\n", framesDrawn / seconds, framesShown / seconds);
      framesDrawn = framesShown = 0;
      statStart = millis();
    }
  }
}

extern "C" void doomOpen(void) {
  if (running) return;
  running = true;
  // Its own task (called from an LVGL event, which holds the LVGL lock). A
  // large stack: the engine's start-up goes deep.
  if (xTaskCreatePinnedToCore(doomTask, "doom", 24576, NULL, 3, NULL, CORE_UI) != pdPASS) running = false;
}

#endif // MOKA_DOOM

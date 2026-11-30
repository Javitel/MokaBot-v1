#if defined(BOARD_WAVESHARE_S3_TOUCH_LCD_35B) || defined(BOARD_JC3248W535)

#include "canvasDisplay.hpp"
#include <Arduino.h>
#include <Arduino_GFX_Library.h>
#include <lvgl.h>
#include "touchInput.hpp"

static Arduino_Canvas *gfx = nullptr;
static uint16_t nativeW = 320, nativeH = 480;
static uint8_t rotation = 1;

// lv debugging can be set in lv_conf.h
#if LV_USE_LOG != 0
static void lvglPrint(const char *buf) {
  Serial.printf(buf);
  Serial.flush();
}
#endif

// The canvas holds the full frame, so LVGL only needs a partial buffer.
static lv_disp_draw_buf_t drawBuf;
static lv_color_t buf[screenWidth * 20];

static void lvglFlush(lv_disp_drv_t *disp, const lv_area_t *area, lv_color_t *color_p) {
  uint32_t w = (area->x2 - area->x1 + 1);
  uint32_t h = (area->y2 - area->y1 + 1);
#if (LV_COLOR_16_SWAP != 0)
  gfx->draw16bitBeRGBBitmap(area->x1, area->y1, (uint16_t *)&color_p->full, w, h);
#else
  gfx->draw16bitRGBBitmap(area->x1, area->y1, (uint16_t *)&color_p->full, w, h);
#endif
  if (lv_disp_flush_is_last(disp)) gfx->flush();
  lv_disp_flush_ready(disp);
}

void canvasDisplayBegin(Arduino_Canvas *canvas, uint16_t w, uint16_t h, uint8_t rot) {
  gfx = canvas;
  nativeW = w;
  nativeH = h;
  rotation = rot;
  lv_init();
#if LV_USE_LOG != 0
  lv_log_register_print_cb(lvglPrint);
#endif
  // The draw buffer must be initialised before the driver that uses it.
  lv_disp_draw_buf_init(&drawBuf, buf, NULL, screenWidth * 20);
  static lv_disp_drv_t disp;
  lv_disp_drv_init(&disp);
  disp.hor_res = screenWidth;
  disp.ver_res = screenHeight;
  disp.flush_cb = lvglFlush;
  disp.draw_buf = &drawBuf;
  lv_disp_drv_register(&disp);
}

// ---- Games -----------------------------------------------------------------

Arduino_GFX *displayGameBegin() {
  touchInputStop();
  return gfx;
}

// Where landscape column X starts in the canvas's frame buffer, which is
// stored in the panel's native portrait order (a screen column is a row in
// memory), and which way rows go: writing column by column keeps the writes
// to PSRAM sequential.
static inline uint16_t *columnStart(uint16_t *fb, int32_t X, int16_t y, int *step) {
  if (rotation == 1) { *step = -1; return fb + X * nativeW + (nativeW - 1 - y); }
  *step = 1;
  return fb + (int32_t)(nativeH - 1 - X) * nativeW + y;
}

void displayGameBlit(const uint8_t *shades, int16_t srcW, int16_t srcH, int16_t gameX, int16_t gy,
                     const uint8_t *overlay, const uint8_t *columnHasOverlay,
                     const uint16_t (*colors)[5], bool redrawAll) {
  uint16_t *fb = gfx ? gfx->getFramebuffer() : nullptr;
  if (!fb) return;
  const int16_t height = srcH * 2;
  for (int16_t X = 0; X < screenWidth; X++) {
    int16_t gameCol = X - gameX;
    bool inGame = gameCol >= 0 && gameCol < srcW * 2;
    bool masked = columnHasOverlay[X];
    // Outside the game only the controls change, and only with the colours.
    if (!inGame && !(masked && redrawAll)) continue;
    const uint8_t *column = shades + (inGame ? (gameCol >> 1) : 0);
    const uint8_t *mask = overlay + (int32_t)X * height;
    int step;
    uint16_t *out = columnStart(fb, X, gy, &step);
    if (!masked) {
      // Game only: no mask to read.
      const uint16_t *plain = colors[0];
      for (int16_t row = 0; row < height; row += 2, column += srcW) {
        uint16_t colour = plain[*column & 0x03];
        out[0] = colour;
        out[step] = colour;
        out += 2 * step;
      }
    }
    else {
      for (int16_t row = 0; row < height; row++, out += step) {
        uint8_t base = inGame ? (column[(row >> 1) * srcW] & 0x03) : 4;
        *out = colors[mask[row]][base];
      }
    }
  }
}

void displayBlitIndexed(const uint8_t *src, int16_t srcW, int16_t srcH, const uint16_t *palette,
                        int16_t dstY, int16_t dstH, const uint8_t *overlay, const uint8_t *columnHasOverlay,
                        const uint16_t *idColours, const uint8_t *idModes) {
  uint16_t *fb = gfx ? gfx->getFramebuffer() : nullptr;
  if (!fb) return;
  // Source row of each destination row (nearest), worked out once.
  static int16_t rowOf[screenHeight];
  static int16_t rowsFor = -1, srcRowsFor = -1;
  if (rowsFor != dstH || srcRowsFor != srcH) {
    for (int16_t r = 0; r < dstH && r < screenHeight; r++) rowOf[r] = (int32_t)r * srcH / dstH;
    rowsFor = dstH;
    srcRowsFor = srcH;
  }
  for (int16_t X = 0; X < screenWidth; X++) {
    const uint8_t *column = src + ((int32_t)X * srcW / screenWidth) * srcH;
    bool masked = columnHasOverlay && columnHasOverlay[X];
    const uint8_t *mask = masked ? overlay + (int32_t)X * dstH : nullptr;
    int step;
    uint16_t *out = columnStart(fb, X, dstY, &step);
    for (int16_t r = 0; r < dstH; r++, out += step) {
      uint16_t colour = palette[column[rowOf[r]]];
      if (mask && mask[r]) {
        uint8_t id = mask[r];
        uint16_t c = idColours[id];
        switch (idModes[id]) {
          case 1: colour = ((colour & 0xF7DE) >> 1) + ((c & 0xF7DE) >> 1); break;   // half and half
          case 2: colour = (colour & 0xE79C) >> 2; break;                             // darken (outline)
          default: colour = c; break;                                                 // solid (labels)
        }
      }
      *out = colour;
    }
  }
}

#endif

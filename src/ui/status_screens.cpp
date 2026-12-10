#include "ui/status_screens.h"

#include <lgfx/v1/lgfx_fonts.hpp>

#include <algorithm>
#include <cstddef>

#include "config.h"
#include "hardware/display.h"
#include "hardware/display_font.h"

namespace {

constexpr int kLineGap = 6;

constexpr auto& kGfxTitle = fonts::FreeSans18pt7b;
constexpr auto& kGfxBody = fonts::FreeSans12pt7b;
constexpr auto& kPortalGfxTitle = fonts::FreeSansBold18pt7b;
constexpr auto& kPortalGfxBody = fonts::FreeSansBold12pt7b;
constexpr auto& kPortalGfxEmphasis = fonts::FreeSansBold18pt7b;
constexpr auto& kConnectingGfxDetail = fonts::FreeSans9pt7b;

struct TextLine {
  const char* text;
  float vlw_size;
  const lgfx::GFXfont* gfx_font;
};

void applyLineStyle(const TextLine& line, float scale) {
  if (displayFontIsSmooth()) {
    displayFontSetSmoothSize(tft, line.vlw_size * scale);
  } else {
    displayFontSetBitmap(tft, line.gfx_font);
  }
}

void drawTextBlock(uint16_t bg, uint16_t fg, const TextLine* lines, size_t count) {
  tft.setRadarViewport(false);
  tft.fillScreen(bg);
  tft.setTextColor(fg, bg);
  tft.setTextDatum(textdatum_t::middle_center);

  const int center_x = tft.width() / 2;
  const float scale = std::min(tft.width() / 240.0f, tft.height() / 180.0f);
  int total_h = 0;
  for (size_t i = 0; i < count; ++i) {
    applyLineStyle(lines[i], scale);
    total_h += tft.fontHeight();
    if (i + 1 < count) {
      total_h += kLineGap;
    }
  }

  int y = (tft.height() - total_h) / 2;
  for (size_t i = 0; i < count; ++i) {
    applyLineStyle(lines[i], scale);
    const int h = tft.fontHeight();
    tft.drawString(lines[i].text, center_x, y + h / 2);
    y += h + kLineGap;
  }
}

void drawRadarLogo(int x, int y) {
  const uint16_t grid = tft.color565(39, 93, 110);
  const uint16_t rim = tft.color565(76, 182, 183);
  const uint16_t aircraft = tft.color565(224, 248, 255);
  tft.drawFastHLine(x - 45, y, 91, grid);
  tft.drawFastVLine(x, y - 45, 91, grid);
  tft.drawCircle(x, y, 27, grid);
  tft.drawCircle(x, y, 45, rim);
  tft.fillSmoothCircle(x - 29, y + 17, 3.0f, rim);
  tft.fillSmoothCircle(x + 27, y - 18, 3.0f, rim);
  tft.fillTriangle(x, y - 23, x - 5, y + 21, x + 5, y + 21, aircraft);
  tft.fillTriangle(x, y - 8, x - 23, y + 13, x + 23, y + 13, aircraft);
  tft.fillTriangle(x, y + 12, x - 11, y + 23, x + 11, y + 23, aircraft);
}

}  // namespace

void statusScreenStarting() {
  tft.setRadarViewport(false);
  tft.fillScreen(config::kColorBlack);
  const int x = tft.width() / 2;
  const int y = tft.height() / 2 - 15;
  drawRadarLogo(x, y);
  tft.setTextDatum(textdatum_t::middle_center);
  tft.setTextColor(tft.color565(167, 193, 205), config::kColorBlack);
  if (displayFontEnsureLoaded(tft)) {
    displayFontSetSmoothSize(tft, 0.85f);
  } else {
    displayFontSetBitmap(tft, &kConnectingGfxDetail);
  }
  tft.drawString("WLAN wird verbunden ...", x, y + 67);
}

void statusScreenPortal() {
  const TextLine lines[] = {
      {"Wi-Fi setup", 1.15f, &kPortalGfxTitle},
      {"1. Join network:", 1.05f, &kPortalGfxBody},
      {config::kPortalApName, 1.12f, &kPortalGfxEmphasis},
      {"2. Open in browser:", 1.05f, &kPortalGfxBody},
      {config::kPortalHostUrl, 1.12f, &kPortalGfxEmphasis},
      {"or 192.168.4.1", 1.0f, &kPortalGfxBody},
  };
  drawTextBlock(config::kColorYellow, config::kTextOnYellow, lines,
                sizeof(lines) / sizeof(lines[0]));
}

void statusScreenConnectFailed() {
  const TextLine lines[] = {
      {"Could not connect", 1.15f, &kGfxTitle},
      {"Check Wi-Fi password", 1.0f, &kGfxBody},
      {"and signal strength.", 1.0f, &kGfxBody},
      {"Hold BOOT 3 sec", 1.0f, &kGfxBody},
      {"to reset Wi-Fi", 1.0f, &kGfxBody},
  };
  drawTextBlock(config::kColorYellow, config::kTextOnYellow, lines,
                sizeof(lines) / sizeof(lines[0]));
}

void statusScreenWifiReset() {
  const TextLine lines[] = {
      {"Wi-Fi reset", 1.15f, &kPortalGfxTitle},
      {"Restarting...", 1.05f, &kPortalGfxBody},
  };
  drawTextBlock(config::kColorYellow, config::kTextOnYellow, lines,
                sizeof(lines) / sizeof(lines[0]));
}

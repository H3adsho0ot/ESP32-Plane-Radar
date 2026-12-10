#pragma once

#include "hardware/lgfx_config.hpp"

extern LGFX tft;

struct DisplayNightSettings {
  uint16_t start_minute;
  uint16_t end_minute;
  uint8_t brightness;
};

void displayInit();
void displayUpdateBrightness();
bool displayWakeIfDimmed();
DisplayNightSettings displayNightSettings();
bool displaySaveNightSettings(const DisplayNightSettings& settings);
void displayPreviewNightBrightness(uint8_t level);
void displayEndBrightnessPreview();

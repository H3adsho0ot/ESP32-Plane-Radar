#include "hardware/display.h"

#include <Arduino.h>
#include <Preferences.h>

#include <ctime>

#include "hardware/display_font.h"

LGFX tft;

namespace {

constexpr char kDisplayPrefs[] = "display";
constexpr char kNightSetting[] = "night";
constexpr DisplayNightSettings kDefaultNightSettings{
    config::kDisplayNightStartMinute, config::kDisplayNightEndMinute,
    config::kDisplayNightBrightness};
constexpr uint16_t kMinutesPerDay = 24 * 60;
constexpr unsigned long kPreviewMs = 10000;
DisplayNightSettings s_settings = kDefaultNightSettings;
int s_local_minute = -1;
bool s_touch_override = false;
unsigned long s_touch_started_ms = 0;
bool s_preview_active = false;
uint8_t s_preview_brightness = 0;
unsigned long s_preview_started_ms = 0;

bool valid(const DisplayNightSettings& settings) {
  return settings.start_minute < kMinutesPerDay && settings.end_minute < kMinutesPerDay &&
         settings.brightness > 0;
}

// Keep all three settings in one NVS entry. Each minute of day fits 11 bits.
constexpr uint32_t encode(const DisplayNightSettings& settings) {
  return static_cast<uint32_t>(settings.brightness) |
         (static_cast<uint32_t>(settings.start_minute) << 8) |
         (static_cast<uint32_t>(settings.end_minute) << 19);
}

void loadNightSettings() {
  Preferences prefs;
  if (!prefs.begin(kDisplayPrefs, true)) {
    return;
  }
  const uint32_t stored = prefs.getUInt(kNightSetting, encode(kDefaultNightSettings));
  prefs.end();
  constexpr uint32_t mask = (1U << 11) - 1;
  const DisplayNightSettings settings{
      static_cast<uint16_t>((stored >> 8) & mask),
      static_cast<uint16_t>((stored >> 19) & mask),
      static_cast<uint8_t>(stored)};
  if (valid(settings)) {
    s_settings = settings;
  }
}

void setBrightness(uint8_t level) {
  if (tft.getBrightness() != level) {
    tft.setBrightness(level);
    Serial.printf("display: brightness %u\n", static_cast<unsigned>(level));
  }
}

bool isScheduledNight() {
  if (s_local_minute < 0 || s_settings.start_minute == s_settings.end_minute) {
    return false;
  }
  const bool past_start = s_local_minute >= s_settings.start_minute;
  const bool before_end = s_local_minute < s_settings.end_minute;
  return s_settings.start_minute < s_settings.end_minute
      ? past_start && before_end : past_start || before_end;
}

void applyBrightnessSchedule(unsigned long now) {
  const bool night = isScheduledNight();
  if (!night || now - s_touch_started_ms >= config::kDisplayTouchBrightnessMs) {
    s_touch_override = false;
  }
  if (s_preview_active && now - s_preview_started_ms < kPreviewMs) {
    setBrightness(s_preview_brightness);
    return;
  }
  s_preview_active = false;
  setBrightness(night && !s_touch_override ? s_settings.brightness
                                            : config::kDisplayDayBrightness);
}

}  // namespace

void displayInit() {
  loadNightSettings();
  tft.initDisplay();
  tft.setBrightness(config::kDisplayDayBrightness);
  tft.setTextWrap(false);
  displayFontInit();
}

void displayUpdateBrightness() {
  constexpr time_t kEarliestSyncedTime = 1700000000;
  static time_t last_minute = -1;
  const time_t clock = time(nullptr);
  if (clock < kEarliestSyncedTime) {
    last_minute = -1;
    s_local_minute = -1;
  } else if (clock / 60 != last_minute) {
    struct tm local{};
    s_local_minute = localtime_r(&clock, &local) ? local.tm_hour * 60 + local.tm_min : -1;
    last_minute = clock / 60;
  }
  applyBrightnessSchedule(millis());
}

bool displayWakeIfDimmed() {
  if (!isScheduledNight() || s_touch_override ||
      tft.getBrightness() == config::kDisplayDayBrightness) {
    return false;
  }
  s_preview_active = false;
  s_touch_override = true;
  s_touch_started_ms = millis();
  setBrightness(config::kDisplayDayBrightness);
  return true;
}

DisplayNightSettings displayNightSettings() { return s_settings; }

bool displaySaveNightSettings(const DisplayNightSettings& settings) {
  if (!valid(settings)) {
    return false;
  }
  const uint32_t stored = encode(settings);
  if (stored != encode(s_settings)) {
    Preferences prefs;
    if (!prefs.begin(kDisplayPrefs, false)) {
      return false;
    }
    const bool saved = prefs.putUInt(kNightSetting, stored) == sizeof(stored);
    prefs.end();
    if (!saved) {
      return false;
    }
    s_settings = settings;
  }
  displayEndBrightnessPreview();
  return true;
}

void displayPreviewNightBrightness(uint8_t level) {
  s_preview_brightness = level;
  s_preview_started_ms = millis();
  s_preview_active = true;
  setBrightness(level);
}

void displayEndBrightnessPreview() {
  s_preview_active = false;
  displayUpdateBrightness();
}

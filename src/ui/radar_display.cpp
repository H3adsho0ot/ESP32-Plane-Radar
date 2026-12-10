#include "ui/radar_display.h"

#include <Arduino.h>
#include <esp_attr.h>
#include <lgfx/v1/lgfx_fonts.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <new>

#include "config.h"
#include "hardware/display.h"
#include "hardware/display_font.h"
#include "services/adsb_client.h"
#include "services/radar_location.h"
#include "services/radar_map.h"
#include "services/radar_weather.h"
#include "ui/radar_range.h"
#include "ui/radar_theme.h"
#include "ui/runway_overlay.h"

namespace ui {
namespace radar {

uint16_t kColorBackground = 0x0000;
uint16_t kColorGrid = 0x0320;
uint16_t kColorLabel = 0xFFFF;
uint16_t kColorCenter = 0xFFFF;
uint16_t kColorAircraft = 0x001F;
uint16_t kColorTrackVector = 0xFFFF;
uint16_t kColorRunway = 0x4D5F;
uint16_t kColorRunwayLabel = 0x7DFF;

}  // namespace radar

namespace {

bool s_label_metrics_ready = false;
bool s_cardinal_use_vlw = false;
bool s_scale_use_vlw = false;
float s_cardinal_vlw_size = 0.56f;
float s_scale_vlw_size = 0.50f;
float s_tag_vlw_size = 0.56f;
const lgfx::GFXfont* s_cardinal_gfx = &fonts::FreeSansBold12pt7b;
const lgfx::GFXfont* s_scale_gfx = &fonts::FreeSansBold9pt7b;
const lgfx::GFXfont* s_tag_gfx = &fonts::FreeSansBold12pt7b;

bool s_tag_label_metrics_ready = false;
bool s_tag_use_vlw = false;

lgfx::LovyanGFX* s_draw = &tft;
LGFX_Sprite s_frame(&tft);
bool s_frame_ready = false;
LGFX_Sprite s_map;
uint32_t s_requested_map_id = 0;
bool s_map_visible = false;

struct BackgroundView {
  double lat;
  double lon;
  uint32_t map_id;
  uint8_t range;
  bool miles;
  bool runways;
  bool map_visible;

  bool operator==(const BackgroundView& other) const {
    return lat == other.lat && lon == other.lon && map_id == other.map_id &&
           range == other.range && miles == other.miles &&
           runways == other.runways && map_visible == other.map_visible;
  }
};

BackgroundView s_background_view{};
bool s_background_view_set = false;
std::unique_ptr<uint8_t[]> s_background;
size_t s_background_bytes = 0;
constexpr int kMapSide = services::radar_map::kImageSize / 2;
constexpr int kMapWidth = services::radar_map::kScreenWidth / 2;
constexpr int kMapInset = (kMapWidth - kMapSide) / 2;
constexpr size_t kFrameBytes = radar::kSize * radar::kSize;
constexpr size_t kMaxPackedMapBytes = 28 * 1024;
constexpr uint8_t kMapPaletteSize = 15;
constexpr int kMapRowsPerBand = 30;
constexpr int kMapBandCount = radar::kSize / kMapRowsPerBand;
std::unique_ptr<uint8_t[]> s_map_bands[kMapBandCount];
uint8_t s_map_palette[kMapPaletteSize];
constexpr size_t kMaxBackgroundBytes = 24 * 1024;
static_assert(kMapSide * 2 == radar::kSize, "Map must fill the radar frame");
static_assert(radar::kSize % kMapRowsPerBand == 0, "Whole bands must cover the map");
static_assert(kFrameBytes <= 65536 && radar::kSize <= 255,
              "Background offsets and span lengths must fit their byte fields");

constexpr int kFlightCardX = 48;
constexpr int kFlightCardY = 163;
constexpr int kFlightCardWidth = 144;
constexpr int kFlightCardHeight = 49;
constexpr int kAircraftTouchRadiusPx = 18;
constexpr uint16_t kColorAccent = 0xFDA5;
constexpr uint16_t kColorAircraftRed = board::kDisplay.swap_aircraft_red_blue ? 0x211F : 0xF904;

struct AircraftDrawItem {
  size_t index = 0;
  int x = 0;
  int y = 0;
  int dist_sq = 0;
  float distance_km = 0.0f;
};

struct LabelBox {
  int x;
  int y;
  int w;
  int h;

  bool overlaps(const LabelBox& other) const {
    return x < other.x + other.w && x + w > other.x &&
           y < other.y + other.h && y + h > other.y;
  }
};

constexpr LabelBox kFlightCard{kFlightCardX, kFlightCardY, kFlightCardWidth,
                              kFlightCardHeight};
constexpr LabelBox kClockBand{0, 0, radar::kSize, 26};
constexpr uint16_t kColorClockBackground = 0x0000;
services::adsb::Aircraft s_planes[services::adsb::kMaxAircraft];
AircraftDrawItem s_aircraft_items[services::adsb::kMaxAircraft];
size_t s_aircraft_item_count = 0;
char s_selected_hex[sizeof(services::adsb::Aircraft::hex)]{};
bool s_flight_card_visible = false;
bool s_weather_visible = false;
bool s_weather_drawn = false;
services::weather::Current s_weather_on_screen;
services::weather::PrecipitationHour s_precipitation_on_screen;

class DrawScope {
 public:
  explicit DrawScope(lgfx::LovyanGFX& gfx) : prev_(s_draw) { s_draw = &gfx; }
  ~DrawScope() { s_draw = prev_; }

 private:
  lgfx::LovyanGFX* prev_;
};

int absDiff(int a, int b) { return std::abs(a - b); }

int measureGfxHeight(const lgfx::GFXfont& font) {
  tft.setFont(&font);
  tft.setTextSize(1);
  return tft.fontHeight();
}

int measureVlwHeight(float size) {
  tft.setTextSize(size);
  return tft.fontHeight();
}

float findVlwSizeForHeight(int target_px) {
  float lo = 0.25f;
  float hi = 1.2f;
  for (int i = 0; i < 16; ++i) {
    const float mid = (lo + hi) * 0.5f;
    if (measureVlwHeight(mid) < target_px) {
      lo = mid;
    } else {
      hi = mid;
    }
  }
  return hi;
}

const lgfx::GFXfont* pickGfxFontClosest(
    int target_px, const lgfx::GFXfont* const* candidates, size_t count) {
  const lgfx::GFXfont* best = candidates[0];
  int best_diff = absDiff(measureGfxHeight(*best), target_px);

  for (size_t i = 1; i < count; ++i) {
    const int diff = absDiff(measureGfxHeight(*candidates[i]), target_px);
    if (diff < best_diff) {
      best_diff = diff;
      best = candidates[i];
    }
  }
  return best;
}

void initLabelMetrics() {
  if (s_label_metrics_ready) {
    return;
  }

  const int cardinal_target = radar::kCardinalLabelHeightPx;

  if (displayFontIsSmooth()) {
    s_cardinal_use_vlw = true;
    s_cardinal_vlw_size = findVlwSizeForHeight(cardinal_target);
    const int cardinal_h = measureVlwHeight(s_cardinal_vlw_size);
    const int scale_target = cardinal_h - radar::kScaleBelowCardinalPx;
    s_scale_use_vlw = true;
    s_scale_vlw_size = findVlwSizeForHeight(scale_target);
  } else {
    const lgfx::GFXfont* cardinal_candidates[] = {&fonts::FreeSansBold12pt7b,
                                                  &fonts::FreeSansBold9pt7b};
    s_cardinal_gfx =
        pickGfxFontClosest(cardinal_target, cardinal_candidates, 2);
    s_cardinal_use_vlw = false;

    const int cardinal_h = measureGfxHeight(*s_cardinal_gfx);
    const int scale_target = cardinal_h - radar::kScaleBelowCardinalPx;
    const lgfx::GFXfont* scale_candidates[] = {&fonts::FreeSansBold9pt7b,
                                               &fonts::FreeSansBold12pt7b};
    s_scale_gfx = pickGfxFontClosest(scale_target, scale_candidates, 2);
    s_scale_use_vlw = false;
  }

  s_label_metrics_ready = true;
}

void initTagLabelMetrics() {
  if (s_tag_label_metrics_ready) {
    return;
  }

  const int target = radar::kAircraftTagLabelHeightPx;
  if (displayFontIsSmooth()) {
    s_tag_use_vlw = true;
    s_tag_vlw_size = findVlwSizeForHeight(target);
  } else {
    const lgfx::GFXfont* tag_candidates[] = {&fonts::FreeSansBold12pt7b,
                                               &fonts::FreeSansBold9pt7b};
    s_tag_gfx = pickGfxFontClosest(target, tag_candidates, 2);
    s_tag_use_vlw = false;
  }

  s_tag_label_metrics_ready = true;
}

void initPalette() {
  radar::kColorBackground = tft.color565(radar::kBgR, radar::kBgG, radar::kBgB);
  radar::kColorGrid = tft.color565(radar::kGridR, radar::kGridG, radar::kGridB);
  radar::kColorLabel = tft.color565(255, 255, 255);
  radar::kColorCenter = tft.color565(255, 255, 255);
  // Match the aircraft color on panels with opposite red/blue order.
  if (board::kDisplay.swap_aircraft_red_blue) {
    radar::kColorAircraft =
        tft.color565(radar::kAircraftB, radar::kAircraftG, radar::kAircraftR);
  } else {
    radar::kColorAircraft =
        tft.color565(radar::kAircraftR, radar::kAircraftG, radar::kAircraftB);
  }
  radar::kColorTrackVector =
      tft.color565(radar::kTrackR, radar::kTrackG, radar::kTrackB);
  radar::kColorRunway =
      tft.color565(radar::kRunwayR, radar::kRunwayG, radar::kRunwayB);
  radar::kColorRunwayLabel = tft.color565(radar::kRunwayLabelR, radar::kRunwayLabelG,
                                          radar::kRunwayLabelB);
}

constexpr float kKmPerDeg = 111.0f;
constexpr float kDegToRad = 3.14159265f / 180.0f;

void offsetKmFromCenter(float lat, float lon, float* dx_km, float* dy_km,
                        float* dist_km) {
  // Longitude degrees shrink toward the poles; scale by cos(latitude) so
  // east-west distance isn't overstated away from the equator.
  const float center_lat_rad =
      static_cast<float>(services::location::lat()) * kDegToRad;
  *dx_km = static_cast<float>(lon - services::location::lon()) * kKmPerDeg *
           cosf(center_lat_rad);
  *dy_km =
      static_cast<float>(lat - services::location::lat()) * kKmPerDeg;
  *dist_km = sqrtf((*dx_km) * (*dx_km) + (*dy_km) * (*dy_km));
}

/**
 * Dead-reckon an aircraft's position from its last-fetched fix along its ground
 * track, so it moves smoothly between ADS-B updates. Uses the same flat
 * 1° ≈ 111 km projection as offsetKmFromCenter(), so it round-trips exactly.
 */
void extrapolatedLatLon(const services::adsb::Aircraft& plane,
                        unsigned long base_ms, float* lat, float* lon) {
  *lat = plane.lat;
  *lon = plane.lon;
  if (base_ms == 0 || plane.gs_knots <= 0.0f) {
    return;
  }
  // Elapsed since the fix was measured = time since fetch + the fix's own age.
  const unsigned long elapsed_ms = (millis() - base_ms) + plane.pos_age_ms;
  const float elapsed_h = static_cast<float>(elapsed_ms) / 3600000.0f;
  const float dist_km = plane.gs_knots * 1.852f * elapsed_h;  // knots -> km
  if (dist_km <= 0.0f) {
    return;
  }
  constexpr float kDegToRad = 0.01745329252f;
  const float rad = plane.track_deg * kDegToRad;  // track: 0 = N, 90 = E
  *lat = plane.lat + (dist_km * cosf(rad)) / kKmPerDeg;
  *lon = plane.lon + (dist_km * sinf(rad)) / kKmPerDeg;
}

float innerRingMaxKm() {
  const float outer_km = radar::rangeCurrent().outer_km;
  return outer_km * (static_cast<float>(radar::kGridOuterRadius -
                                       radar::kAircraftInsideRingInsetPx) /
                     static_cast<float>(radar::kGridOuterRadius));
}

/** Flat lat/lon as x/y: 1° ≈ 111 km, north = screen up. */
void latLonToScreen(float lat, float lon, int* out_x, int* out_y) {
  const float outer_km = radar::rangeCurrent().outer_km;
  const float px_per_km = static_cast<float>(radar::kGridOuterRadius) / outer_km;

  float dx_km = 0.0f;
  float dy_km = 0.0f;
  float dist_km = 0.0f;
  offsetKmFromCenter(lat, lon, &dx_km, &dy_km, &dist_km);

  *out_x = radar::kCenterX + static_cast<int>(lroundf(dx_km * px_per_km));
  *out_y = radar::kCenterY - static_cast<int>(lroundf(dy_km * px_per_km));
}

bool isInsideOuterRingKm(float dist_km) { return dist_km <= innerRingMaxKm(); }

int distSqFromCenter(int x, int y) {
  const int dx = x - radar::kCenterX;
  const int dy = y - radar::kCenterY;
  return dx * dx + dy * dy;
}

bool isInsideOuterRing(int x, int y) {
  const int max_r = radar::kGridOuterRadius - radar::kAircraftInsideRingInsetPx;
  return distSqFromCenter(x, y) <= max_r * max_r;
}

/** Rim dot from true bearing; always on screen edge (even if target is 50+ km away). */
bool beyondRingEdgeDotFromLatLon(float lat, float lon, int* out_x, int* out_y) {
  float dx_km = 0.0f;
  float dy_km = 0.0f;
  float dist_km = 0.0f;
  offsetKmFromCenter(lat, lon, &dx_km, &dy_km, &dist_km);
  if (dist_km < 0.01f) {
    return false;
  }
  if (isInsideOuterRingKm(dist_km)) {
    return false;
  }

  const int cx = radar::kCenterX;
  const int cy = radar::kCenterY;
  const int rim_r = radar::kCenterX - radar::kBeyondRingScreenMarginPx;
  const float angle_rad = atan2f(dx_km, dy_km);

  *out_x = cx + static_cast<int>(lroundf(sinf(angle_rad) * rim_r));
  *out_y = cy - static_cast<int>(lroundf(cosf(angle_rad) * rim_r));
  return true;
}

void drawBeyondRingDot(int x, int y) {
  s_draw->fillSmoothCircle(x, y, radar::kBeyondRingDotRadiusPx,
                           kColorAircraftRed);
}

void clipPointToOuterRing(int x0, int y0, int* x1, int* y1) {
  const int max_r = radar::kGridOuterRadius;
  const int max_r_sq = max_r * max_r;
  if (distSqFromCenter(*x1, *y1) <= max_r_sq) {
    return;
  }

  const int dx = *x1 - x0;
  const int dy = *y1 - y0;
  float t = 1.0f;
  for (int step = 0; step < 20; ++step) {
    const int px = x0 + static_cast<int>(lroundf(dx * t));
    const int py = y0 + static_cast<int>(lroundf(dy * t));
    if (distSqFromCenter(px, py) <= max_r_sq) {
      *x1 = px;
      *y1 = py;
      return;
    }
    t -= 0.05f;
    if (t <= 0.0f) {
      *x1 = x0;
      *y1 = y0;
      return;
    }
  }
}

int speedLineLengthPx(float gs_knots) {
  if (gs_knots <= 0.0f) {
    return 0;
  }

  // Fixed screen scale: 60 s horizon at gs, not tied to current range zoom.
  constexpr float kKmPerKnotPerHorizon =
      1.852f * radar::kAircraftTrackHorizonSec / 3600.0f;
  const float px =
      gs_knots * kKmPerKnotPerHorizon * radar::kGridOuterRadius /
      radar::kAircraftTrackRefOuterKm * radar::kAircraftTrackLengthScale;

  const int len = static_cast<int>(px + 0.5f);
  if (len < radar::kAircraftSpeedLineMinPx) {
    return radar::kAircraftSpeedLineMinPx;
  }
  return len;
}

void noseTip(int cx, int cy, float heading_deg, int* tip_x, int* tip_y) {
  constexpr float kDegToRad = 0.01745329252f;
  const float rad = heading_deg * kDegToRad;
  *tip_x = cx + static_cast<int>(lroundf(sinf(rad) * radar::kAircraftNoseLenPx));
  *tip_y = cy - static_cast<int>(lroundf(cosf(rad) * radar::kAircraftNoseLenPx));
}

void drawAircraftSymbol(int cx, int cy, const services::adsb::Aircraft& plane,
                        uint16_t color) {
  constexpr float kDegToRad = 0.01745329252f;
  const float rad = plane.nose_deg * kDegToRad;
  const float sin_h = sinf(rad);
  const float cos_h = cosf(rad);

  int tip_x = 0;
  int tip_y = 0;
  noseTip(cx, cy, plane.nose_deg, &tip_x, &tip_y);

  const int tail_x = cx - lroundf(sin_h * radar::kAircraftTailLenPx);
  const int tail_y = cy + lroundf(cos_h * radar::kAircraftTailLenPx);
  const int tail_dx = lroundf(cos_h * radar::kAircraftTailHalfPx);
  const int tail_dy = lroundf(sin_h * radar::kAircraftTailHalfPx);
  const int wing_dx = lroundf(cos_h * 6);
  const int wing_dy = lroundf(sin_h * 6);
  if (plane.rotorcraft) {
    s_draw->fillSmoothCircle(cx, cy, 2.5f, color);
    s_draw->drawWideLine(cx - wing_dx, cy - wing_dy, cx + wing_dx, cy + wing_dy, 1.0f, color);
  } else {
    const int wing_x = cx - lroundf(sin_h * 2);
    const int wing_y = cy + lroundf(cos_h * 2);
    s_draw->fillTriangle(cx + lroundf(sin_h * 3), cy - lroundf(cos_h * 3),
                         wing_x + wing_dx, wing_y + wing_dy,
                         wing_x - wing_dx, wing_y - wing_dy, color);
  }
  s_draw->drawWideLine(tip_x, tip_y, tail_x, tail_y, 1.0f, color);
  s_draw->drawLine(tail_x + tail_dx, tail_y + tail_dy,
                   tail_x - tail_dx, tail_y - tail_dy, color);
}

void drawSpeedVector(int cx, int cy, float heading_deg, float track_deg,
                     float gs_knots, uint16_t color) {
  const int len = speedLineLengthPx(gs_knots);
  if (len <= 0) {
    return;
  }

  int tip_x = 0;
  int tip_y = 0;
  noseTip(cx, cy, heading_deg, &tip_x, &tip_y);

  constexpr float kDegToRad = 0.01745329252f;
  const float rad = track_deg * kDegToRad;
  int ex = tip_x + static_cast<int>(lroundf(sinf(rad) * len));
  int ey = tip_y - static_cast<int>(lroundf(cosf(rad) * len));
  clipPointToOuterRing(tip_x, tip_y, &ex, &ey);
  if (ex == tip_x && ey == tip_y) {
    return;
  }
  s_draw->drawWideLine(tip_x, tip_y, ex, ey, radar::kAircraftTrackLineHalfWidth,
                       color);
}

void applyTagStyle() {
  if (s_tag_use_vlw) {
    displayFontEnsureLoaded(*s_draw);
    displayFontSetSmoothSize(*s_draw, s_tag_vlw_size);
  } else {
    displayFontSetBitmap(*s_draw, s_tag_gfx);
  }
}

void drawCallsigns() {
  initTagLabelMetrics();
  applyTagStyle();
  s_draw->setTextDatum(textdatum_t::top_left);
  s_draw->setTextColor(radar::kColorLabel, radar::kColorBackground);
  constexpr size_t kMaxLabels = 4;
  LabelBox labels[kMaxLabels];
  size_t label_count = 0;
  const int height = s_draw->fontHeight() + 2;
  constexpr int kGap = radar::kAircraftNoseLenPx + radar::kAircraftLabelGapPx;
  const int label_radius_sq = radar::kGridOuterRadius * radar::kGridOuterRadius;
  // Place the nearer callsigns first and leave room around all aircraft.
  for (size_t n = s_aircraft_item_count; n > 0 && label_count < kMaxLabels; --n) {
    const auto& item = s_aircraft_items[n - 1];
    const auto& plane = s_planes[item.index];
    if (!plane.callsign[0] ||
        (s_flight_card_visible && strcmp(plane.hex, s_selected_hex) == 0)) {
      continue;
    }

    const int width = s_draw->textWidth(plane.callsign) + 6;
    const bool to_right = item.x < radar::kCenterX;
    const LabelBox label{to_right ? item.x + kGap : item.x - kGap - width,
                         item.y - height / 2, width, height};
    const int outer_x =
        abs(label.x - radar::kCenterX) > abs(label.x + width - radar::kCenterX)
            ? label.x : label.x + width;
    const int outer_y = item.y < radar::kCenterY ? label.y : label.y + height;
    if (distSqFromCenter(outer_x, outer_y) > label_radius_sq ||
        (s_flight_card_visible && label.overlaps(kFlightCard)) ||
        label.overlaps(kClockBand)) {
      continue;
    }

    bool overlaps = false;
    for (size_t l = 0; l < label_count && !overlaps; ++l) {
      overlaps = label.overlaps(labels[l]);
    }
    for (size_t p = 0; p < s_aircraft_item_count && !overlaps; ++p) {
      const auto& other = s_aircraft_items[p];
      overlaps = label.overlaps({other.x - 7, other.y - 7, 15, 15});
    }
    if (!overlaps) {
      s_draw->fillRoundRect(label.x, label.y, width, height, 3,
                            radar::kColorBackground);
      s_draw->drawString(plane.callsign, label.x + 3, label.y + 1);
      labels[label_count++] = label;
    }
  }
}

void drawCloseButton(int x, int y) {
  s_draw->drawCircle(x, y, 9, kColorAccent);
  s_draw->drawWideLine(x - 4, y - 4, x + 4, y + 4, 1.0f, kColorAccent);
  s_draw->drawWideLine(x + 4, y - 4, x - 4, y + 4, 1.0f, kColorAccent);
}

void drawFlightCard(const AircraftDrawItem& item) {
  const auto& plane = s_planes[item.index];
  s_draw->fillRoundRect(kFlightCard.x, kFlightCard.y, kFlightCard.w, kFlightCard.h,
                        7, radar::kColorBackground);
  s_draw->drawRoundRect(kFlightCard.x, kFlightCard.y, kFlightCard.w, kFlightCard.h,
                        7, kColorAccent);

  applyTagStyle();
  s_draw->setTextDatum(textdatum_t::top_center);
  s_draw->setTextColor(kColorAccent, radar::kColorBackground);
  s_draw->drawString(plane.callsign[0] ? plane.callsign : plane.hex,
                     radar::kCenterX, kFlightCard.y + 4);
  drawCloseButton(kFlightCardX + kFlightCardWidth - 14, kFlightCardY + 13);

  char line[32];
  snprintf(line, sizeof(line), "%s  /  %s", plane.type[0] ? plane.type : "--",
           plane.alt[0] ? plane.alt : "--");
  s_draw->setTextSize(1);
  s_draw->setTextColor(radar::kColorLabel, radar::kColorBackground);
  s_draw->drawString(line, radar::kCenterX, kFlightCard.y + 22, &fonts::Font0);
  const bool miles = radar::useMiles();
  char speed[12] = "-- kt";
  if (plane.gs_knots > 0) {
    snprintf(speed, sizeof(speed), "%ld kt", lroundf(plane.gs_knots));
  }
  snprintf(line, sizeof(line), "%s / %.1f %s", speed,
           item.distance_km / (miles ? 1.609344f : 1.0f), miles ? "mi" : "km");
  s_draw->drawString(line, radar::kCenterX, kFlightCard.y + 35, &fonts::Font0);
}

struct BeyondDotDrawItem {
  int x = 0;
  int y = 0;
  int dist_sq = 0;
};

void sortDrawItemsFarFirst(AircraftDrawItem* items, size_t count) {
  for (size_t i = 1; i < count; ++i) {
    const AircraftDrawItem key = items[i];
    size_t j = i;
    while (j > 0 && items[j - 1].dist_sq < key.dist_sq) {
      items[j] = items[j - 1];
      --j;
    }
    items[j] = key;
  }
}

void sortBeyondDotsFarFirst(BeyondDotDrawItem* items, size_t count) {
  for (size_t i = 1; i < count; ++i) {
    const BeyondDotDrawItem key = items[i];
    size_t j = i;
    while (j > 0 && items[j - 1].dist_sq < key.dist_sq) {
      items[j] = items[j - 1];
      --j;
    }
    items[j] = key;
  }
}

void drawAircraft() {
  initLabelMetrics();

  // Snapshot under the adsb lock (the fetch may run on another thread).
  unsigned long base_ms = 0;
  const size_t n = services::adsb::snapshotAircraft(
      s_planes, services::adsb::kMaxAircraft, &base_ms);

  BeyondDotDrawItem dots[services::adsb::kMaxAircraft];
  s_aircraft_item_count = 0;
  size_t dot_count = 0;

  for (size_t i = 0; i < n; ++i) {
    // Dead-reckoned position for smooth motion between fetches.
    float lat = 0.0f;
    float lon = 0.0f;
    extrapolatedLatLon(s_planes[i], base_ms, &lat, &lon);

    float dx_km = 0.0f;
    float dy_km = 0.0f;
    float dist_km = 0.0f;
    offsetKmFromCenter(lat, lon, &dx_km, &dy_km, &dist_km);

    if (isInsideOuterRingKm(dist_km)) {
      int x = 0;
      int y = 0;
      latLonToScreen(lat, lon, &x, &y);
      auto& item = s_aircraft_items[s_aircraft_item_count++];
      item.index = i;
      item.x = x;
      item.y = y;
      item.dist_sq = distSqFromCenter(x, y);
      item.distance_km = dist_km;
      continue;
    }

    int dot_x = 0;
    int dot_y = 0;
    if (!beyondRingEdgeDotFromLatLon(lat, lon, &dot_x, &dot_y)) {
      continue;
    }
    dots[dot_count].x = dot_x;
    dots[dot_count].y = dot_y;
    dots[dot_count].dist_sq = distSqFromCenter(dot_x, dot_y);
    ++dot_count;
  }

  sortBeyondDotsFarFirst(dots, dot_count);
  for (size_t d = 0; d < dot_count; ++d) {
    constexpr int radius = radar::kBeyondRingDotRadiusPx;
    const int y = std::max(dots[d].y, kClockBand.y + kClockBand.h + radius);
    drawBeyondRingDot(dots[d].x, y);
  }

  sortDrawItemsFarFirst(s_aircraft_items, s_aircraft_item_count);
  const AircraftDrawItem* selected = nullptr;
  for (size_t d = 0; d < s_aircraft_item_count; ++d) {
    const auto& item = s_aircraft_items[d];
    const auto& plane = s_planes[item.index];
    drawSpeedVector(item.x, item.y, plane.nose_deg, plane.track_deg, plane.gs_knots,
                    radar::kColorTrackVector);
    drawAircraftSymbol(item.x, item.y, plane,
                       plane.military ? kColorAircraftRed : radar::kColorAircraft);
    if (s_selected_hex[0] && strcmp(plane.hex, s_selected_hex) == 0) {
      selected = &item;
    }
  }
  s_flight_card_visible = selected != nullptr;
  if (selected) {
    const auto& plane = s_planes[selected->index];
    s_draw->drawCircle(selected->x, selected->y, 11, kColorAccent);
    drawAircraftSymbol(selected->x, selected->y, plane,
                       plane.military ? kColorAircraftRed : kColorAccent);
  } else {
    s_selected_hex[0] = '\0';
  }
  drawCallsigns();
  if (selected) {
    drawFlightCard(*selected);
  }
}

enum class WeatherIcon : uint8_t { Sun, PartlyCloudy, Cloud, Rain, Snow, Fog, Thunder, None };

struct WeatherCondition {
  const char* description;
  WeatherIcon icon;
};

WeatherCondition weatherCondition(uint8_t code) {
  if (code == 0) return {"Klar", WeatherIcon::Sun};
  if (code <= 2) return {"Wolkig", WeatherIcon::PartlyCloudy};
  if (code == 3) return {"Bedeckt", WeatherIcon::Cloud};
  if (code == 45 || code == 48) return {"Nebel", WeatherIcon::Fog};
  if (code >= 51 && code <= 57) return {"Nieselregen", WeatherIcon::Rain};
  if (code >= 61 && code <= 67) return {"Regen", WeatherIcon::Rain};
  if ((code >= 71 && code <= 77) || code == 85 || code == 86) {
    return {"Schnee", WeatherIcon::Snow};
  }
  if (code >= 80 && code <= 82) return {"Regenschauer", WeatherIcon::Rain};
  if (code >= 95) return {"Gewitter", WeatherIcon::Thunder};
  return {"Wetterlage offen", WeatherIcon::None};
}

struct WeatherGlyph {
  int x;
  int y;
  float scale;

  int pixels(int value) const { return static_cast<int>(lroundf(value * scale)); }
  int left(int dx) const { return x + pixels(dx); }
  int top(int dy) const { return y + pixels(dy); }

  void line(int x0, int y0, int x1, int y1, float half_width, uint16_t color) const {
    s_draw->drawWideLine(left(x0), top(y0), left(x1), top(y1),
                         std::max(0.55f, half_width * scale), color);
  }

  void circle(int dx, int dy, int radius, uint16_t color) const {
    s_draw->fillCircle(left(dx), top(dy), pixels(radius), color);
  }

  void triangle(int x0, int y0, int x1, int y1, int x2, int y2, uint16_t color) const {
    s_draw->fillTriangle(left(x0), top(y0), left(x1), top(y1), left(x2), top(y2), color);
  }
};

void drawWeatherSun(const WeatherGlyph& glyph) {
  constexpr int inner = 13;
  constexpr int outer = 19;
  glyph.circle(0, 0, 9, kColorAccent);
  for (int direction : {-1, 1}) {
    glyph.line(0, direction * inner, 0, direction * outer, 1, kColorAccent);
    glyph.line(direction * inner, 0, direction * outer, 0, 1, kColorAccent);
    glyph.line(direction * 9, -9, direction * 14, -14, 1, kColorAccent);
    glyph.line(direction * 9, 9, direction * 14, 14, 1, kColorAccent);
  }
}

void drawWeatherIcon(WeatherIcon icon, int x, int y, float scale = 1.0f) {
  if (icon == WeatherIcon::None) {
    return;
  }
  WeatherGlyph glyph{x, y, scale};
  if (icon == WeatherIcon::Sun) {
    drawWeatherSun(glyph);
    return;
  }
  if (icon == WeatherIcon::PartlyCloudy) {
    drawWeatherSun({glyph.left(-9), glyph.top(-9), scale});
    glyph.x = glyph.left(3);
    glyph.y = glyph.top(5);
  }

  const auto cloud = radar::kColorLabel;
  const auto water = radar::kColorRunwayLabel;
  s_draw->fillRoundRect(glyph.left(-19), glyph.top(-3), glyph.pixels(38),
                       glyph.pixels(13), glyph.pixels(6), cloud);
  glyph.circle(-9, -4, 8, cloud);
  glyph.circle(2, -7, 11, cloud);
  glyph.circle(12, -2, 7, cloud);

  if (icon == WeatherIcon::Rain) {
    for (int offset : {-10, 0, 10}) {
      glyph.line(offset + 2, 14, offset - 1, 21, 1.5f, water);
    }
  } else if (icon == WeatherIcon::Snow) {
    glyph.line(0, 13, 0, 26, 1, water);
    glyph.line(-6, 16, 6, 23, 1, water);
    glyph.line(-6, 23, 6, 16, 1, water);
  } else if (icon == WeatherIcon::Fog) {
    glyph.line(-15, 15, 15, 15, 0.5f, water);
    glyph.line(-11, 20, 11, 20, 0.5f, water);
  } else if (icon == WeatherIcon::Thunder) {
    glyph.triangle(2, 9, -5, 18, 5, 17, kColorAccent);
    glyph.triangle(5, 15, -2, 25, -2, 17, kColorAccent);
  }
}

services::weather::PrecipitationHour currentPrecipitation(const services::weather::Current& weather) {
  const uint32_t now = static_cast<uint32_t>(time(nullptr));
  for (const auto& hour : weather.precipitation) {
    if (hour.end_time > now && hour.end_time - now <= 3600) {
      return hour;
    }
  }
  return {};
}

void drawWeatherPage(const services::weather::Current& weather,
                     const services::weather::PrecipitationHour& precipitation, int top) {
  using services::weather::Status;
  const int cx = s_draw->width() / 2;
  s_draw->fillRect(0, top, s_draw->width(), radar::kSize, radar::kColorBackground);

  applyTagStyle();
  s_draw->setTextDatum(textdatum_t::middle_center);
  s_draw->setTextColor(kColorAccent);
  s_draw->drawString("Wetter", cx, top + 39);

  s_draw->setTextColor(radar::kColorLabel);
  if (weather.status == Status::Ready) {
    const auto condition = weatherCondition(weather.weather_code);
    drawWeatherIcon(condition.icon, cx - 43, top + 81);
    char line[40];
    snprintf(line, sizeof(line), "%.0f", weather.temperature_c);
    s_draw->setTextSize(1.5f);
    const int left = cx + 29 - (s_draw->textWidth(line, &fonts::Font4) + 23) / 2;
    s_draw->setTextDatum(textdatum_t::middle_left);
    const int width = s_draw->drawString(line, left, top + 82, &fonts::Font4);
    s_draw->drawCircle(left + width + 5, top + 73, 2, radar::kColorLabel);
    s_draw->drawString("C", left + width + 10, top + 82, &fonts::Font2);
    s_draw->setTextSize(1);
    s_draw->setTextDatum(textdatum_t::middle_center);
    s_draw->drawString(condition.description, cx, top + 117, &fonts::Font2);
    snprintf(line, sizeof(line), "Wind %.0f km/h", weather.wind_kmh);
    s_draw->drawString(line, cx, top + 143, &fonts::Font2);
    snprintf(line, sizeof(line), "Luftfeuchte %u %%", weather.humidity_percent);
    s_draw->drawString(line, cx, top + 163, &fonts::Font2);
    if (precipitation.end_time) {
      const auto end = static_cast<time_t>(precipitation.end_time);
      struct tm local{};
      localtime_r(&end, &local);
      snprintf(line, sizeof(line), "Niederschlag %u %% bis %02d:%02d",
               static_cast<unsigned>(precipitation.percent), local.tm_hour, local.tm_min);
      s_draw->drawString(line, cx, top + 182, &fonts::Font2);
    }
  } else {
    s_draw->setTextSize(1);
    const char* message = weather.status == Status::Failed
        ? "Keine Wetterdaten" : "Wetter wird geladen";
    s_draw->drawString(message, cx, top + 117, &fonts::Font2);
  }
  const auto arrow = radar::kColorLabel;
  s_draw->drawWideLine(cx - 5, top + 206, cx, top + 201, 1, arrow);
  s_draw->drawWideLine(cx, top + 201, cx + 5, top + 206, 1, arrow);
  s_draw->drawWideLine(cx, top + 202, cx, top + 213, 1, arrow);
}

void refreshWeatherPage() {
  if (tft.setRadarViewport(false)) {
    s_weather_drawn = false;
  }
  const auto lat = services::location::lat();
  const auto lon = services::location::lon();
  services::weather::request(lat, lon);
  const auto weather = services::weather::snapshot(lat, lon);
  const auto precipitation = currentPrecipitation(weather);
  if (s_weather_drawn && weather.status == s_weather_on_screen.status &&
      weather.temperature_c == s_weather_on_screen.temperature_c &&
      weather.wind_kmh == s_weather_on_screen.wind_kmh &&
      weather.weather_code == s_weather_on_screen.weather_code &&
      weather.humidity_percent == s_weather_on_screen.humidity_percent &&
      precipitation.end_time == s_precipitation_on_screen.end_time &&
      precipitation.percent == s_precipitation_on_screen.percent) {
    return;
  }
  s_weather_drawn = true;
  s_weather_on_screen = weather;
  s_precipitation_on_screen = precipitation;
  const DrawScope scope(tft);
  tft.startWrite();
  drawWeatherPage(weather, precipitation, 0);
  tft.endWrite();
}

void drawStartupCredits() {
  static bool finished = false;
  if (finished) {
    return;
  }
  static const unsigned long started_ms = millis();
  constexpr unsigned long kCreditDurationMs = 5000;
  if (millis() - started_ms >= kCreditDurationMs) {
    finished = true;
    return;
  }
  const bool show_map = services::radar_map::styleUrl()[0] != '\0';
#if PLANE_RADAR_HAS_TOUCH
  constexpr bool show_weather = true;
#else
  constexpr bool show_weather = false;
#endif
  const int lines = (show_map ? 2 : 0) + (show_weather ? 1 : 0);
  if (lines == 0) {
    return;
  }
  s_draw->fillRoundRect(34, 48, 172, lines * 15 + 7, 5, radar::kColorBackground);
  s_draw->setTextSize(1);
  s_draw->setTextDatum(textdatum_t::middle_center);
  s_draw->setTextColor(radar::kColorLabel, radar::kColorBackground);
  if (show_map) {
    s_draw->drawString("(c) OpenStreetMap", radar::kCenterX, 60, &fonts::Font2);
    s_draw->drawString("(c) OpenMapTiles", radar::kCenterX, 75, &fonts::Font2);
  }
  if (show_weather) {
    s_draw->drawString("Wetter: Open-Meteo", radar::kCenterX, show_map ? 90 : 60, &fonts::Font2);
  }
}

void drawClock() {
  s_draw->fillRect(kClockBand.x, kClockBand.y, kClockBand.w, kClockBand.h,
                   kColorClockBackground);
  static time_t last_minute = -1;
  static char label[6] = "--:--";
  const time_t now = time(nullptr);
  constexpr time_t kEarliestSyncedTime = 1700000000;
  if (now >= kEarliestSyncedTime && now / 60 != last_minute) {
    if (last_minute == -1) {
      Serial.println("clock: synchronized");
    }
    struct tm local{};
    localtime_r(&now, &local);
    strftime(label, sizeof(label), "%H:%M", &local);
    last_minute = now / 60;
  }

  WeatherIcon icon = WeatherIcon::None;
#if PLANE_RADAR_HAS_TOUCH
  if (now >= kEarliestSyncedTime) {
    const auto lat = services::location::lat();
    const auto lon = services::location::lon();
    if (services::weather::request(lat, lon) && s_background) {
      // Rebuild the sparse grid cache after HTTPS releases its buffers.
      s_background.reset();
      s_background_bytes = 0;
      s_background_view_set = false;
    }
    const auto weather = services::weather::snapshot(lat, lon);
    if (weather.status == services::weather::Status::Ready) {
      icon = weatherCondition(weather.weather_code).icon;
    }
  }
#endif

  applyTagStyle();
  s_draw->setTextDatum(textdatum_t::middle_center);
  s_draw->setTextColor(radar::kColorLabel);
  constexpr int cy = kClockBand.h / 2 + 2;
  if (icon == WeatherIcon::None) {
    s_draw->drawString(label, radar::kCenterX, cy);
  } else {
    drawWeatherIcon(icon, radar::kCenterX - 27, cy, 0.36f);
    s_draw->drawString(label, radar::kCenterX + 10, cy);
    static bool reported = false;
    if (!reported) {
      Serial.println("clock: weather icon drawn");
      reported = true;
    }
  }
}

void applyCardinalStyle() {
  if (s_cardinal_use_vlw) {
    displayFontSetSmoothSize(*s_draw, s_cardinal_vlw_size);
  } else {
    displayFontSetBitmap(*s_draw, s_cardinal_gfx);
  }
}

void applyScaleStyle() {
  if (s_scale_use_vlw) {
    displayFontSetSmoothSize(*s_draw, s_scale_vlw_size);
  } else {
    displayFontSetBitmap(*s_draw, s_scale_gfx);
  }
}

void drawCardinalLabel(const char* text, int x, int y, textdatum_t datum) {
  applyCardinalStyle();
  s_draw->setTextDatum(datum);
  s_draw->setTextColor(radar::kColorLabel);
  s_draw->drawString(text, x, y);
}

void drawGridRing(int cx, int cy, int r, uint16_t color) {
  if (r <= 0) {
    return;
  }
  const int thickness =
      std::max(1, static_cast<int>(radar::kGridStrokeHalfWidth * 2.0f));
  for (int i = 0; i < thickness && r - i > 0; ++i) {
    s_draw->drawCircle(cx, cy, r - i, color);
  }
}

void drawRings(int cx, int cy, int outer_radius) {
  for (int i = 1; i <= radar::kRingCount; ++i) {
    const int r = (outer_radius * i) / radar::kRingCount;
    drawGridRing(cx, cy, r, radar::kColorGrid);
  }
}

void drawCrosshairs(int cx, int cy, int radius, uint16_t color) {
  s_draw->drawWideLine(cx, cy - radius, cx, cy + radius,
                       radar::kGridStrokeHalfWidth, color);
  s_draw->drawWideLine(cx - radius, cy, cx + radius, cy,
                       radar::kGridStrokeHalfWidth, color);
}

void drawCenterDot(int cx, int cy) {
  s_draw->fillSmoothCircle(cx, cy, radar::kCenterDotRadius, radar::kColorCenter);
}

void drawCardinalLabels() {
  const int cx = radar::kCenterX;
  const int cy = radar::kCenterY;
  const int edge = radar::kSize - 1;

  drawCardinalLabel("S", cx, edge + radar::kCardinalSouthOffsetY,
                    textdatum_t::bottom_center);
  drawCardinalLabel("W", 0, cy, textdatum_t::middle_left);
  drawCardinalLabel("E", edge, cy, textdatum_t::middle_right);
}

int scaleLabelAnchorX(int cx, int outer_radius) {
  return cx + outer_radius - radar::kScaleGapFromOuterRing;
}

void drawScaleLabel(int cx, int cy, int outer_radius) {
  char scale_label[12];
  radar::formatCurrentRing3Label(scale_label, sizeof(scale_label));
  applyScaleStyle();
  s_draw->setTextDatum(textdatum_t::middle_right);
  s_draw->setTextColor(radar::kColorLabel);
  s_draw->drawString(scale_label, scaleLabelAnchorX(cx, outer_radius), cy);
}

struct MapPalette {
  uint8_t colors[kMapPaletteSize]{};
  uint8_t indices[256];

  explicit MapPalette(const uint8_t* pixels) {
    uint16_t counts[256]{};
    for (size_t i = 0; i < kFrameBytes; ++i) {
      ++counts[pixels[i]];
    }
    memset(indices, kMapPaletteSize, sizeof(indices));
    for (uint8_t i = 0; i < kMapPaletteSize; ++i) {
      auto* most_used = std::max_element(counts, counts + 256);
      if (*most_used == 0) {
        break;
      }
      const auto color = static_cast<uint8_t>(most_used - counts);
      colors[i] = color;
      indices[color] = i;
      *most_used = 0;
    }
  }
};

// Keep every RGB332 pixel. Runs store one color. Literal blocks store bytes
// or pack two palette indices per byte, with index 15 escaping a raw color.
size_t packMapBand(const uint8_t* pixels, const MapPalette& palette, uint8_t* output) {
  size_t used = 0;
  for (int y = 0; y < kMapRowsPerBand; ++y) {
    const uint8_t* row = pixels + y * radar::kSize;
    for (int x = 0; x < radar::kSize;) {
      const int run_limit = std::min(radar::kSize, x + 128);
      int end = x + 1;
      while (end < run_limit && row[end] == row[x]) {
        ++end;
      }
      const bool run = end - x >= 3;
      if (!run) {
        const int limit = std::min(radar::kSize, x + 64);
        while (end < limit &&
               !(end + 2 < radar::kSize && row[end] == row[end + 1] &&
                 row[end] == row[end + 2])) {
          ++end;
        }
      }
      const int count = end - x;
      int data_size = run ? 1 : count;
      bool indexed = false;
      if (!run) {
        int nibbles = count;
        for (int i = x; i < end; ++i) {
          if (palette.indices[row[i]] == kMapPaletteSize) {
            nibbles += 2;
          }
        }
        const int indexed_size = (nibbles + 1) / 2;
        if (indexed_size < data_size) {
          indexed = true;
          data_size = indexed_size;
        }
      }
      if (output) {
        const uint8_t mode = run ? 0x80 : (indexed ? 0x40 : 0);
        output[used] = static_cast<uint8_t>(mode | (count - 1));
        uint8_t* data = output + used + 1;
        if (indexed) {
          int nibble = 0;
          const auto put = [&](uint8_t value) {
            if (nibble & 1) {
              data[nibble / 2] |= value;
            } else {
              data[nibble / 2] = value << 4;
            }
            ++nibble;
          };
          for (int i = x; i < end; ++i) {
            const uint8_t color = row[i];
            const uint8_t index = palette.indices[color];
            put(index);
            if (index == kMapPaletteSize) {
              put(color >> 4);
              put(color & 0x0F);
            }
          }
        } else {
          memcpy(data, row + x, data_size);
        }
      }
      used += 1 + data_size;
      x = end;
    }
  }
  return used;
}

const uint8_t* unpackMapRow(const uint8_t* packed, uint8_t* row) {
  const uint8_t* const end = row + radar::kSize;
  while (row < end) {
    const uint8_t control = *packed++;
    if (control & 0x80) {
      const int count = (control & 0x7F) + 1;
      memset(row, *packed++, count);
      row += count;
    } else {
      const int count = (control & 0x3F) + 1;
      if (control & 0x40) {
        int nibble = 0;
        const auto read = [&]() -> uint8_t {
          const uint8_t value = packed[nibble / 2];
          return (nibble++ & 1) ? (value & 0x0F) : (value >> 4);
        };
        for (int i = 0; i < count; ++i) {
          const uint8_t index = read();
          if (index == kMapPaletteSize) {
            const uint8_t high = read();
            row[i] = (high << 4) | read();
          } else {
            row[i] = s_map_palette[index];
          }
        }
        packed += (nibble + 1) / 2;
      } else {
        memcpy(row, packed, count);
        packed += count;
      }
      row += count;
    }
  }
  return packed;
}

void clearMapBands() {
  for (auto& band : s_map_bands) {
    band.reset();
  }
}

size_t cacheFullMap(const uint8_t* pixels, std::unique_ptr<uint8_t[]>& jpeg) {
  const MapPalette palette(pixels);
  constexpr size_t kPixelsPerBand = kMapRowsPerBand * radar::kSize;
  size_t sizes[kMapBandCount];
  size_t total = sizeof(s_map_palette);
  for (int i = 0; i < kMapBandCount; ++i) {
    sizes[i] = packMapBand(pixels + i * kPixelsPerBand, palette, nullptr);
    total += sizes[i];
  }
  if (total > kMaxPackedMapBytes) {
    Serial.printf("map: full image needs %u packed bytes\n", static_cast<unsigned>(total));
    return 0;
  }
  // Decoding is complete. Release the download before retaining the map.
  jpeg.reset();
  s_map.deleteSprite();
  // Small bands can use fragmented heap while the Wi-Fi tasks are active.
  for (int i = 0; i < kMapBandCount; ++i) {
    auto& band = s_map_bands[i];
    band.reset(new (std::nothrow) uint8_t[sizes[i]]);
    if (!band) {
      Serial.printf("map: full image buffer unavailable, largest free block %u bytes\n",
                    ESP.getMaxAllocHeap());
      clearMapBands();
      return 0;
    }
    packMapBand(pixels + i * kPixelsPerBand, palette, band.get());
  }
  memcpy(s_map_palette, palette.colors, sizeof(s_map_palette));
  return total;
}

void updateMap() {
  const uint32_t request_id = services::radar_map::request(
      services::location::lat(), services::location::lon(),
      radar::rangeCurrent().outer_km);
  if (request_id != s_requested_map_id) {
    s_requested_map_id = request_id;
    s_map_visible = false;
    clearMapBands();
  }
  if (request_id == 0) {
    if (s_map.getBuffer()) {
      s_map.deleteSprite();
    }
    return;
  }

  if (s_map_visible) {
    return;
  }
  auto image = services::radar_map::takeImage(request_id);
  if (!image.jpeg) {
    return;
  }

  // Release the old grid cache while decoding and storing the replacement map.
  s_background.reset();
  s_background_bytes = 0;
  s_background_view_set = false;
  const bool decoded_frame = s_frame_ready &&
      !services::radar_map::kWideMap &&
      s_frame.drawJpg(image.jpeg.get(), image.size, 0, 0, radar::kSize, radar::kSize);
  if (decoded_frame) {
    const auto* pixels = static_cast<const uint8_t*>(s_frame.getBuffer());
    const size_t packed_size = cacheFullMap(pixels, image.jpeg);
    if (packed_size != 0) {
      s_map_visible = true;
      Serial.printf("map: JPEG decoded (%.0f km), %dx%d, %u bytes packed\n",
                    radar::rangeCurrent().ring3_km, radar::kSize, radar::kSize,
                    static_cast<unsigned>(packed_size));
      return;
    }
    image.jpeg.reset();
  }

  if (!s_map.getBuffer()) {
    s_map.setColorDepth(lgfx::color_depth_t::rgb332_1Byte);
    s_map.createSprite(kMapWidth, kMapSide);
  }
  auto* half_map = static_cast<uint8_t*>(s_map.getBuffer());
  if (half_map && decoded_frame) {
    // Reuse the decoded RGB332 pixels and avoid overlapping a second JPEG decoder
    // and its buffer with the fallback sprite allocation.
    const auto* pixels = static_cast<const uint8_t*>(s_frame.getBuffer());
    for (int y = 0; y < kMapSide; ++y) {
      const auto* row = pixels + y * 2 * radar::kSize;
      for (int x = 0; x < kMapSide; ++x) {
        half_map[y * kMapSide + x] = row[x * 2];
      }
    }
    s_map_visible = true;
  } else if (half_map) {
    s_map_visible = s_map.drawJpg(image.jpeg.get(), image.size, 0, 0,
                                  kMapWidth, kMapSide, 0, 0,
                                  services::radar_map::kWideMap ? 1.0f : 0.5f);
  }
  if (s_map_visible) {
    Serial.printf("map: JPEG decoded (%.0f km), %dx%d%s\n",
                  radar::rangeCurrent().ring3_km, kMapWidth, kMapSide,
                  services::radar_map::kWideMap ? " wide" : " fallback");
  } else {
    Serial.println(half_map ? "map: JPEG decode failed" : "map: fallback buffer unavailable");
    services::radar_map::retryImage(request_id);
  }
}

void drawMapBase(lgfx::LovyanGFX& gfx) {
  if (!s_map_visible) {
    gfx.fillScreen(radar::kColorBackground);
    return;
  }
  if (s_map_bands[0]) {
    const bool direct = &gfx != &s_frame;
    lgfx::rgb332_t row[radar::kSize];
    auto* frame = static_cast<uint8_t*>(s_frame.getBuffer());
    int y = 0;
    if (direct) {
      gfx.startWrite();
    }
    for (const auto& band : s_map_bands) {
      const uint8_t* packed = band.get();
      for (int i = 0; i < kMapRowsPerBand; ++i, ++y) {
        auto* dst = direct ? reinterpret_cast<uint8_t*>(row) : frame + y * radar::kSize;
        packed = unpackMapRow(packed, dst);
        if (direct) {
          gfx.pushImage(0, y, radar::kSize, 1, row);
        }
      }
    }
    if (direct) {
      gfx.endWrite();
    }
    return;
  }

  if (&gfx != &s_frame) {
    s_map.pushRotateZoom(&gfx, radar::kCenterX, radar::kCenterY, 0, 2, 2);
    return;
  }

  // Both RGB332 row widths (120 and 240) are multiples of four. Double
  // each byte and each row directly instead of doing an affine transform.
  const auto* src = static_cast<const uint8_t*>(s_map.getBuffer()) + kMapInset;
  auto* dst = static_cast<uint16_t*>(s_frame.getBuffer());
  for (int y = 0; y < kMapSide; ++y) {
    for (int x = 0; x < kMapSide; ++x) {
      dst[x] = static_cast<uint16_t>(src[x]) * 0x0101;
    }
    memcpy(dst + kMapSide, dst, radar::kSize);
    src += kMapWidth;
    dst += 2 * kMapSide;
  }
}

template <typename Gfx>
void drawStaticGrid(Gfx& gfx) {
  initPalette();
  initLabelMetrics();
  const DrawScope scope(gfx);
  displayFontEnsureLoaded(gfx);
  const int cx = radar::kCenterX;
  const int cy = radar::kCenterY;
  const int grid_r = radar::kGridOuterRadius;

  drawMapBase(gfx);
  drawRings(cx, cy, grid_r);
  drawCrosshairs(cx, cy, grid_r, radar::kColorGrid);
  runway::drawLargeAirportRunways(gfx);
  drawCenterDot(cx, cy);
  drawCardinalLabels();
  drawScaleLabel(cx, cy, grid_r);
  gfx.setTextDatum(textdatum_t::top_left);
}

bool ensureFrameSprite() {
  if (s_frame_ready) {
    return true;
  }
  s_frame.setColorDepth(lgfx::color_depth_t::rgb332_1Byte);
  if (!s_frame.createSprite(radar::kSize, radar::kSize)) {
    Serial.println("radar: frame sprite alloc failed");
    return false;
  }
  s_frame_ready = true;
  return true;
}

// Save only the pixels changed by the static radar grid. Each span holds a
// two-byte pixel offset, its length, and the replacement RGB332 pixels.
size_t encodeBackground(const uint8_t* pixels, uint8_t* output) {
  const auto* map = s_map_visible ? static_cast<const uint8_t*>(s_map.getBuffer())
                                  : nullptr;
  const uint8_t blank = pixels[0];  // The radar grid never reaches this corner.
  const bool full_map = s_map_bands[0] != nullptr;
  const uint8_t* packed = nullptr;
  uint8_t full_row[radar::kSize];
  const int base_shift = full_map ? 0 : 1;
  size_t encoded = 0;
  for (int y = 0; y < radar::kSize; ++y) {
    const unsigned row_offset = y * radar::kSize;
    const uint8_t* base_row = map ? map + (y / 2) * kMapWidth + kMapInset : nullptr;
    if (full_map) {
      if (y % kMapRowsPerBand == 0) {
        packed = s_map_bands[y / kMapRowsPerBand].get();
      }
      packed = unpackMapRow(packed, full_row);
      base_row = full_row;
    }
    const auto differs = [&](int x) {
      return pixels[row_offset + x] != (base_row ? base_row[x >> base_shift] : blank);
    };
    for (int x = 0; x < radar::kSize;) {
      if (!differs(x)) {
        ++x;
        continue;
      }

      const unsigned offset = row_offset + x;
      const int start = x++;
      while (x < radar::kSize && differs(x)) {
        ++x;
      }
      const int length = x - start;
      const size_t next = encoded + 3 + length;
      if (next > kMaxBackgroundBytes) {
        return next;
      }
      if (output) {
        output[encoded] = static_cast<uint8_t>(offset);
        output[encoded + 1] = static_cast<uint8_t>(offset >> 8);
        output[encoded + 2] = static_cast<uint8_t>(length);
        memcpy(output + encoded + 3, pixels + offset, length);
      }
      encoded = next;
    }
  }
  return encoded;
}

void restoreBackground() {
  const BackgroundView view{services::location::lat(), services::location::lon(),
                            s_requested_map_id, radar::rangeIndex(),
                            radar::useMiles(), radar::showRunways(), s_map_visible};
  auto* pixels = static_cast<uint8_t*>(s_frame.getBuffer());
  if (!s_background_view_set || !(view == s_background_view)) {
    s_background_view = view;
    s_background_view_set = true;
    s_background.reset();
    s_background_bytes = 0;
    drawStaticGrid(s_frame);

    if (services::weather::requestActive()) {
      s_background_view_set = false;
      return;
    }

    const size_t encoded = encodeBackground(pixels, nullptr);
    const size_t network_heap_reserve = (s_map_bands[0] ? 60 : 64) * 1024;
    if (encoded <= kMaxBackgroundBytes &&
        ESP.getFreeHeap() >= encoded + network_heap_reserve) {
      s_background.reset(new (std::nothrow) uint8_t[encoded]);
      if (s_background) {
        s_background_bytes = encodeBackground(pixels, s_background.get());
      }
    } else if (encoded <= kMaxBackgroundBytes) {
      // TLS can temporarily use the heap while the map arrives.
      s_background_view_set = false;
    }
    return;
  }

  if (!s_background) {
    drawStaticGrid(s_frame);
    return;
  }
  drawMapBase(s_frame);
  for (size_t i = 0; i < s_background_bytes;) {
    const unsigned offset = s_background[i] | (s_background[i + 1] << 8);
    const size_t length = s_background[i + 2];
    memcpy(pixels + offset, s_background.get() + i + 3, length);
    i += 3 + length;
  }
}

void pushRadarRows(int top = 0) {
  const int height = radar::kSize - top;
  if (height <= 0) {
    return;
  }
  // Convert the compact sprite through a 256-entry table into alternating
  // SPI-native buffers. Reuse a buffer only after its DMA transfer finishes.
  constexpr int kRowsPerTransfer = 4;
  constexpr int kPixelsPerTransfer = services::radar_map::kScreenWidth * kRowsPerTransfer;
  DMA_ATTR static lgfx::swap565_t strips[2][kPixelsPerTransfer];
  static lgfx::swap565_t colors[256];
  static bool colors_ready = false;
  if (!colors_ready) {
    for (unsigned i = 0; i < 256; ++i) {
      colors[i] = lgfx::rgb332_t(static_cast<uint8_t>(i));
    }
    colors_ready = true;
  }

  const auto* pixels = static_cast<const uint8_t*>(s_frame.getBuffer());
  const int width = tft.width();
  const int inset = (width - radar::kSize) / 2;
  const auto* map = s_map_visible ? static_cast<const uint8_t*>(s_map.getBuffer()) : nullptr;
  tft.startWrite();
  tft.setAddrWindow(0, top, width, height);
  for (int y = 0; y < height; y += kRowsPerTransfer) {
    auto* strip = strips[(y / kRowsPerTransfer) & 1];
    const int rows = std::min(kRowsPerTransfer, height - y);
    for (int row = 0; row < rows; ++row) {
      auto* out = strip + row * width;
      const auto* map_row = map ? map + ((y + row) / 2) * kMapWidth : nullptr;
      for (int x = 0; x < inset; ++x) {
        out[x] = colors[map_row ? map_row[x / 2] : 0];
      }
      for (int x = 0; x < radar::kSize; ++x) {
        out[inset + x] = colors[pixels[x]];
      }
      for (int x = inset + radar::kSize; x < width; ++x) {
        out[x] = colors[map_row ? map_row[x / 2] : 0];
      }
      pixels += radar::kSize;
    }
    const int count = rows * width;
    if constexpr (board::kDisplay.driver == board::Panel::ILI9341_2) {
      tft.writePixels(strip, count);
    } else {
      tft.waitDMA();
      tft.writePixelsDMA(strip, count);
    }
  }
  tft.waitDMA();
  tft.endWrite();
}

void prepareRadarFrame() {
  updateMap();
  restoreBackground();
  const DrawScope scope(s_frame);
  drawAircraft();
  drawStartupCredits();
  drawClock();
}

void slidePages(bool to_weather) {
  tft.setRadarViewport(false);
  constexpr unsigned long kSlideMs = 220;
  const auto weather = services::weather::snapshot(services::location::lat(),
                                                    services::location::lon());
  const auto precipitation = currentPrecipitation(weather);
  const unsigned long start_ms = millis();
  int previous = to_weather ? 0 : radar::kSize;
  const DrawScope scope(tft);
  for (;;) {
    const auto elapsed = std::min(millis() - start_ms, kSlideMs);
    const int distance = elapsed * radar::kSize / kSlideMs;
    const int split = to_weather ? distance : radar::kSize - distance;
    if (split != previous) {
      pushRadarRows(split);
      if (split > 0) {
        tft.setClipRect(0, 0, tft.width(), split);
        tft.startWrite();
        drawWeatherPage(weather, precipitation, split - radar::kSize);
        tft.endWrite();
        tft.clearClipRect();
      }
      previous = split;
    }
    if (elapsed == kSlideMs) {
      break;
    }
    delay(1);
  }
  if (to_weather) {
    s_weather_on_screen = weather;
    s_precipitation_on_screen = precipitation;
    s_weather_drawn = true;
  }
}

// Draw moving objects over the cached map and grid, then send one frame over SPI.
void renderFrame() {
  const unsigned long start_us = micros();
  prepareRadarFrame();
  pushRadarRows();
  tft.setTextDatum(textdatum_t::top_left);

  // Report a short startup sample for each display mode.
  static bool measured_map = false;
  static bool measured_cache = false;
  static unsigned long first_frame_us = 0;
  static unsigned long total_render_us = 0;
  static unsigned frames = 0;
  const bool has_cache = s_background != nullptr;
  if (measured_map != s_map_visible || measured_cache != has_cache) {
    measured_map = s_map_visible;
    measured_cache = has_cache;
    frames = 0;
    total_render_us = 0;
  }
  constexpr unsigned kSampleFrames = 16;
  if (frames < kSampleFrames) {
    if (frames == 0) {
      first_frame_us = start_us;
    }
    total_render_us += micros() - start_us;
    if (++frames == kSampleFrames) {
      const float hz = 1000000.0f * (kSampleFrames - 1) / (start_us - first_frame_us);
      Serial.printf("radar: %s %.1f ms/frame, %.1f fps, %u MHz, %u bytes free, %u cache\n",
                    measured_map ? "map" : "grid", total_render_us / (1000.0f * frames),
                    hz, getCpuFrequencyMhz(), ESP.getFreeHeap(),
                    static_cast<unsigned>(s_background_bytes));
    }
  }
}

}  // namespace

void radarDisplayDraw() {
  s_weather_drawn = false;
  radarDisplayRefreshAircraft();
}

void radarDisplayRefreshAircraft() {
  if (s_weather_visible) {
    refreshWeatherPage();
    return;
  }
  if (ensureFrameSprite()) {
    tft.setRadarViewport(false);
    renderFrame();
    return;
  }

  // Fallback when the sprite can't be allocated: draw straight to the panel.
  tft.setRadarViewport(true);
  const DrawScope scope(tft);
  updateMap();
  drawStaticGrid(tft);
  drawAircraft();
  drawStartupCredits();
  drawClock();
  tft.setTextDatum(textdatum_t::top_left);
}

void radarDisplayShowWeather() {
  if (s_weather_visible) {
    return;
  }
  s_weather_drawn = false;
  if (s_frame_ready) {
    slidePages(true);
  }
  // Regenerate the grid cache on return. Keep the frame reserved so a TLS
  // allocation cannot force the radar into drawing layers directly to the LCD.
  s_background.reset();
  s_background_bytes = 0;
  s_background_view_set = false;
  s_weather_visible = true;
  radarDisplayRefreshAircraft();
}

void radarDisplayDismissWeather() {
  if (s_weather_visible) {
    s_weather_visible = false;
    if (s_frame_ready) {
      prepareRadarFrame();
      slidePages(false);
    } else {
      radarDisplayRefreshAircraft();
    }
  }
}

bool radarDisplayHandleTouch(int x, int y) {
  if (s_weather_visible) {
    return true;
  }
  const LabelBox touch{x, y, 1, 1};
  if (s_flight_card_visible && kFlightCard.overlaps(touch)) {
    s_selected_hex[0] = '\0';
    radarDisplayRefreshAircraft();
    return true;
  }
  if (kClockBand.overlaps(touch)) {
    return true;
  }

  const services::adsb::Aircraft* nearest = nullptr;
  int best_dist_sq = kAircraftTouchRadiusPx * kAircraftTouchRadiusPx;
  for (size_t i = 0; i < s_aircraft_item_count; ++i) {
    const auto& item = s_aircraft_items[i];
    const int dx = x - item.x;
    const int dy = y - item.y;
    const int dist_sq = dx * dx + dy * dy;
    const auto& plane = s_planes[item.index];
    if (plane.hex[0] && dist_sq <= best_dist_sq) {
      best_dist_sq = dist_sq;
      nearest = &plane;
    }
  }
  if (!nearest) {
    s_selected_hex[0] = '\0';
    return false;
  }

  if (strcmp(s_selected_hex, nearest->hex) == 0) {
    s_selected_hex[0] = '\0';
  } else {
    memcpy(s_selected_hex, nearest->hex, sizeof(s_selected_hex));
  }
  radarDisplayRefreshAircraft();
  return true;
}

}  // namespace ui

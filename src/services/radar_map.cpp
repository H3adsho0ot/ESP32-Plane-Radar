#include "services/radar_map.h"

#include <HTTPClient.h>
#include <Preferences.h>
#include <WiFi.h>
#include <sys/time.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <limits>
#include <new>
#include <utility>

#include "ui/radar_theme.h"

namespace services::radar_map {
namespace {

constexpr char kPrefsNamespace[] = "radarmap";
constexpr char kUrlKey[] = "style";
constexpr size_t kMaxJpegSize = 32 * 1024;
constexpr unsigned long kRetryMs = 5000;
constexpr double kDegreesToRadians = 0.017453292519943295;

struct View {
  uint32_t id = 0;
  double lat = 0;
  double lon = 0;
  float radius_km = 0;
};

SemaphoreHandle_t s_lock = nullptr;
char s_style[kStyleUrlLength + 1]{};
View s_requested;
Image s_image;
uint32_t s_fetched_id = 0;

bool validStyleUrl(const char* value) {
  constexpr char kAllowed[] =
      "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._:/";
  constexpr size_t kSchemeLength = sizeof("http://") - 1;
  const size_t length = strlen(value);
  if (length == 0) {
    return true;
  }
  if (length > kStyleUrlLength || strncmp(value, "http://", kSchemeLength) != 0 ||
      strspn(value, kAllowed) != length) {
    return false;
  }
  const char* path = strchr(value + kSchemeLength, '/');
  constexpr char kStylesPath[] = "/styles/";
  return path && path > value + kSchemeLength &&
         strncmp(path, kStylesPath, sizeof(kStylesPath) - 1) == 0 &&
         path[sizeof(kStylesPath) - 1] != '\0';
}

bool staticMapUrl(const char* style, const View& view, char* out, size_t length) {
  // Match the radar's local km/degree approximation and the display's aspect
  // ratio so the extra map area leaves the distance rings at the same scale.
  constexpr double kMercatorLatitudeLimit = 85.05112878;
  const double latitude = view.lat * kDegreesToRadians;
  const double degrees_per_pixel = view.radius_km /
      (ui::radar::kGridOuterRadius * 111.0 * cos(latitude));
  const double half_width_deg = degrees_per_pixel * (kScreenWidth / 2.0);
  const double half_height_rad = degrees_per_pixel * (kImageSize / 2.0) * kDegreesToRadians;
  const double center_y = asinh(tan(latitude));
  const double south = atan(sinh(center_y - half_height_rad)) / kDegreesToRadians;
  const double north = atan(sinh(center_y + half_height_rad)) / kDegreesToRadians;
  const double west = view.lon - half_width_deg;
  const double east = view.lon + half_width_deg;
  if (south < -kMercatorLatitudeLimit || north > kMercatorLatitudeLimit ||
      west < -180 || east > 180) {
    return false;
  }

  const int count = snprintf(out, length, "%s/static/%.6f,%.6f,%.6f,%.6f/%dx%d.jpg?padding=0",
                             style, west, south, east, north, kJpegWidth, kJpegHeight);
  return count > 0 && static_cast<size_t>(count) < length;
}

// HTTPClient handles chunk framing and timeouts. This sink bounds RAM use
// even if the server doesn't send a Content-Length.
class JpegSink : public Stream {
 public:
  JpegSink(uint8_t* bytes, size_t capacity) : bytes_(bytes), capacity_(capacity) {}
  size_t write(uint8_t byte) override { return write(&byte, 1); }
  size_t write(const uint8_t* buffer, size_t size) override {
    if (size > capacity_ - used_) {
      return 0;
    }
    memcpy(bytes_ + used_, buffer, size);
    used_ += size;
    return size;
  }
  int available() override { return 0; }
  int read() override { return -1; }
  int peek() override { return -1; }
  void flush() override {}

 private:
  uint8_t* bytes_;
  size_t capacity_;
  size_t used_ = 0;
};

void syncClockFromMapServer(const String& date) {
  constexpr time_t kEarliestSyncedTime = 1700000000;
  if (date.isEmpty() || time(nullptr) >= kEarliestSyncedTime) {
    return;
  }
  struct tm utc{};
  const char* end = strptime(date.c_str(), "%a, %d %b %Y %H:%M:%S GMT", &utc);
  const int year = utc.tm_year + 1900;
  if (!end || *end != '\0' || year < 2023 || year > 2099) {
    return;
  }

  // The HTTP Date header is UTC, while mktime interprets a local time.
  const auto leap = [](int y) { return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0); };
  constexpr int month_lengths[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  int days = utc.tm_mday - 1;
  for (int y = 1970; y < year; ++y) {
    days += 365 + leap(y);
  }
  for (int month = 0; month < utc.tm_mon; ++month) {
    days += month_lengths[month] + (month == 1 && leap(year));
  }
  const int64_t seconds = days * 86400LL + utc.tm_hour * 3600 +
                          utc.tm_min * 60 + utc.tm_sec;
  if (seconds >= kEarliestSyncedTime &&
      seconds <= std::numeric_limits<time_t>::max() &&
      time(nullptr) < kEarliestSyncedTime) {
    const timeval server_time{static_cast<time_t>(seconds), 0};
    settimeofday(&server_time, nullptr);
  }
}

Image download(const char* url) {
  WiFiClient client;
  HTTPClient http;
  http.setConnectTimeout(2500);
  http.setTimeout(4000);
  if (!http.begin(client, url)) {
    return {};
  }
  static const char* kDateHeader[] = {"Date"};
  http.collectHeaders(kDateHeader, 1);
  const int status = http.GET();
  const int expected_size = http.getSize();
  if (status != HTTP_CODE_OK || expected_size > static_cast<int>(kMaxJpegSize)) {
    Serial.printf("map: HTTP response %d or image too large\n", status);
    return {};
  }

  const size_t capacity =
      expected_size > 0 ? static_cast<size_t>(expected_size) : kMaxJpegSize;
  Image image;
  image.jpeg.reset(new (std::nothrow) uint8_t[capacity]);
  if (!image.jpeg) {
    Serial.printf("map: %u-byte JPEG buffer unavailable, largest free block %u bytes\n",
                  static_cast<unsigned>(capacity), ESP.getMaxAllocHeap());
    return {};
  }
  JpegSink sink(image.jpeg.get(), capacity);
  const int bytes = http.writeToStream(&sink);
  if (bytes < 4 || image.jpeg[0] != 0xFF || image.jpeg[1] != 0xD8 ||
      image.jpeg[bytes - 2] != 0xFF || image.jpeg[bytes - 1] != 0xD9) {
    Serial.println("map: incomplete or invalid JPEG");
    return {};
  }
  image.size = static_cast<size_t>(bytes);
  syncClockFromMapServer(http.header("Date"));
  return image;
}

}  // namespace

void init() {
  s_lock = xSemaphoreCreateMutex();
  Preferences prefs;
  if (prefs.begin(kPrefsNamespace, true)) {
    prefs.getString(kUrlKey, s_style, sizeof(s_style));
    prefs.end();
  }
  if (!validStyleUrl(s_style)) {
    s_style[0] = '\0';
  }
}

const char* styleUrl() { return s_style; }

bool saveStyleUrl(const char* url) {
  if (!s_lock || !validStyleUrl(url)) {
    return false;
  }
  char trimmed[kStyleUrlLength + 1];
  strlcpy(trimmed, url, sizeof(trimmed));
  size_t length = strlen(trimmed);
  while (length > 0 && trimmed[length - 1] == '/') {
    trimmed[--length] = '\0';
  }
  if (!validStyleUrl(trimmed)) {
    return false;
  }
  if (strcmp(s_style, trimmed) == 0) {
    return true;
  }
  Preferences prefs;
  if (!prefs.begin(kPrefsNamespace, false)) {
    return false;
  }
  const bool saved = length ? prefs.putString(kUrlKey, trimmed) == length
                            : prefs.remove(kUrlKey);
  prefs.end();
  if (!saved) {
    return false;
  }

  xSemaphoreTake(s_lock, portMAX_DELAY);
  strlcpy(s_style, trimmed, sizeof(s_style));
  ++s_requested.id;
  s_image = {};
  xSemaphoreGive(s_lock);
  return true;
}

uint32_t request(double lat, double lon, float radius_km) {
  if (!s_lock || !s_style[0]) {
    return 0;
  }
  xSemaphoreTake(s_lock, portMAX_DELAY);
  if (s_requested.lat != lat || s_requested.lon != lon ||
      s_requested.radius_km != radius_km) {
    ++s_requested.id;
    s_requested.lat = lat;
    s_requested.lon = lon;
    s_requested.radius_km = radius_km;
    s_image = {};
  }
  const uint32_t id = s_requested.id;
  xSemaphoreGive(s_lock);
  return id;
}

Image takeImage(uint32_t request_id) {
  Image image;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  if (request_id == s_fetched_id && request_id == s_requested.id) {
    image = std::move(s_image);
  }
  xSemaphoreGive(s_lock);
  return image;
}

void retryImage(uint32_t request_id) {
  xSemaphoreTake(s_lock, portMAX_DELAY);
  if (request_id == s_fetched_id && request_id == s_requested.id) {
    s_fetched_id = 0;
  }
  xSemaphoreGive(s_lock);
}

void fetchRequestedImage() {
  if (!s_lock) {
    return;
  }
  static uint32_t attempted_id = 0;
  static unsigned long last_attempt_ms = 0;
  const unsigned long now = millis();

  xSemaphoreTake(s_lock, portMAX_DELAY);
  const View view = s_requested;
  char style[sizeof(s_style)];
  strlcpy(style, s_style, sizeof(style));
  const bool should_fetch = style[0] && view.radius_km > 0 &&
      view.id != s_fetched_id &&
      (view.id != attempted_id || now - last_attempt_ms >= kRetryMs);
  xSemaphoreGive(s_lock);
  if (!should_fetch) {
    return;
  }

  attempted_id = view.id;
  char url[kStyleUrlLength + 112];
  last_attempt_ms = now;
  if (!staticMapUrl(style, view, url, sizeof(url))) {
    return;
  }
  Image image = download(url);
  last_attempt_ms = millis();
  if (!image.jpeg) {
    return;
  }

  xSemaphoreTake(s_lock, portMAX_DELAY);
  if (view.id == s_requested.id) {
    s_image = std::move(image);
    s_fetched_id = view.id;
    Serial.println("map: OpenMapTiles image loaded");
  }
  xSemaphoreGive(s_lock);
}

}  // namespace services::radar_map

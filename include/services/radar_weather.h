#pragma once

#include <cstddef>
#include <cstdint>

namespace services::weather {

enum class Status : uint8_t { Idle, Loading, Ready, Failed };

struct PrecipitationHour {
  uint32_t end_time = 0;
  uint8_t percent = 0;
};

constexpr size_t kPrecipitationHours = 2;

struct Current {
  Status status = Status::Idle;
  float temperature_c = 0;
  float wind_kmh = 0;
  uint8_t humidity_percent = 0;
  uint8_t weather_code = 0;
  PrecipitationHour precipitation[kPrecipitationHours];
};

// Called from the UI. Returns true when it schedules a new refresh.
bool request(double latitude, double longitude);
bool requestActive();
Current snapshot(double latitude, double longitude);

// Called by the ADS-B task so only one TLS session uses the heap at a time.
void fetchRequested();

}  // namespace services::weather

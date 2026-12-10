#pragma once

#include <cstdint>

namespace config {

// --- Wi-Fi portal ---
constexpr char kPortalApName[] = "PlaneRadar-Setup";
constexpr char kPortalIp[] = "192.168.4.1";
/** mDNS host (no ".local" suffix); browser: http://plane-radar.local */
constexpr char kPortalHostname[] = "plane-radar";
constexpr char kPortalHostUrl[] = "plane-radar.local";

/** Per-attempt STA connect wait (ms); retried kWifiConnectAttempts times. */
constexpr unsigned long kWifiConnectAttemptMs = 15000;
constexpr uint8_t kWifiConnectAttempts = 3;
constexpr unsigned long kWifiPortalTimeoutSec = 0;  // 0 = no timeout while configuring
constexpr unsigned long kWifiConnectPollMs = 50;
/** Wait after disconnect before reconnecting (avoids portal on brief drops). */
constexpr unsigned long kWifiDownGraceMs = 4000;
/** Minimum interval between background reconnect tries. */
constexpr unsigned long kWifiReconnectIntervalMs = 15000;

// --- BOOT button (active LOW) ---
constexpr unsigned long kBootResetHoldMs = 3000UL;
/** Ignore BOOT taps shorter than this (debounce). */
constexpr unsigned long kBootTapMinMs = 40UL;

// --- Logical display used by the radar, weather and setup UI ---
constexpr int kDisplayWidth = 240;
constexpr int kDisplayHeight = 240;
constexpr uint8_t kDisplayDayBrightness = 255;
constexpr uint8_t kDisplayNightBrightness = 8;
constexpr uint16_t kDisplayNightStartMinute = 22 * 60;
constexpr uint16_t kDisplayNightEndMinute = 9 * 60;
constexpr unsigned long kDisplayTouchBrightnessMs = 5 * 60 * 1000UL;

// --- Radar center defaults (overridden via WiFi setup portal) ---
constexpr double kDefaultRadarLat = 52.3676;
constexpr double kDefaultRadarLon = 4.9041;

/** Poll adsb.fi (API public limit: 1 req/s). */
constexpr unsigned long kAdsbFetchIntervalMs = 5000;
/** Distance from the radar center to query on every ADS-B request. */
constexpr float kAdsbFetchRadiusKm = 25.0f;
/** Display cadence for extrapolated aircraft positions. */
constexpr unsigned long kRadarRedrawIntervalMs = 100;
/** Show fixed-wing and unclassified aircraft on the ground as well as rotorcraft. */
constexpr bool kAdsbShowGroundAircraft = false;

// --- UI colors (RGB565) — status screens ---
constexpr uint16_t kColorBlack = 0x0000;
constexpr uint16_t kColorYellow = 0xFFE0;
constexpr uint16_t kTextOnYellow = kColorBlack;
constexpr uint16_t kTextOnBlack = 0xFFFF;

}  // namespace config

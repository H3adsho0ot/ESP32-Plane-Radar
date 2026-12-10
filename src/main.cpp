/**
 * Plane Radar — WiFi setup and radar UI.
 */

#include <Arduino.h>
#include <WiFi.h>

#include "config.h"
#include "hardware/display.h"
#include "hardware/touch_input.h"
#include "services/adsb_client.h"
#include "services/radar_location.h"
#include "services/radar_map.h"
#include "services/radar_weather.h"
#include "services/wifi_setup.h"
#include "ui/radar_display.h"
#include "ui/radar_range.h"
#include "ui/status_screens.h"

namespace {

bool g_radar_visible = false;
bool g_map_task_started = false;
unsigned long g_wifi_down_since = 0;
unsigned long g_last_reconnect_ms = 0;
unsigned long g_last_redraw_ms = 0;

void showRadarIfConnected() {
  if (WiFi.status() != WL_CONNECTED) {
    g_radar_visible = false;
    return;
  }
  static bool clock_started = false;
  if (!clock_started) {
    configTzTime("CET-1CEST,M3.5.0,M10.5.0/3", "de.pool.ntp.org",
                 "time.cloudflare.com");
    clock_started = true;
  }
  ui::radarDisplayDraw();
  g_radar_visible = true;
}

void onRangeTap() {
  ui::radar::rangeNext();
  if (g_radar_visible && WiFi.status() == WL_CONNECTED) {
    ui::radarDisplayDraw();
    g_last_redraw_ms = millis();
  }
  ui::radar::rangeSave();
  char range_label[12];
  ui::radar::formatCurrentRing3Label(range_label, sizeof(range_label));
  Serial.printf("Range: %s (outer ~%.0f km)\n", range_label,
                ui::radar::rangeCurrent().outer_km);
}

void handleControls() {
  bootButtonPollLongPress();
  bool range_tapped = bootButtonConsumeTap();
#if PLANE_RADAR_HAS_BACKLIGHT
  displayUpdateBrightness();
#endif
#if PLANE_RADAR_HAS_TOUCH
  TouchEvent event{};
  const bool received = touchInputRead(event, range_tapped ? 0 : 10);
  static uint32_t wake_sequence = 0;
  if (received && PLANE_RADAR_HAS_BACKLIGHT && displayWakeIfDimmed()) {
    wake_sequence = event.sequence;
  } else if (g_radar_visible && received && !range_tapped &&
             event.sequence != wake_sequence && event.action != TouchAction::Begin) {
    if (event.action == TouchAction::SwipeDown) {
      ui::radarDisplayShowWeather();
    } else if (event.action == TouchAction::SwipeUp) {
      ui::radarDisplayDismissWeather();
    } else {
      range_tapped = !ui::radarDisplayHandleTouch(event.x, event.y);
    }
    if (!range_tapped) {
      g_last_redraw_ms = millis();
    }
  }
#endif
  if (range_tapped) {
    onRangeTap();
  }
}

void mapFetchTask(void*) {
  for (;;) {
    if (WiFi.status() == WL_CONNECTED) {
      services::radar_map::fetchRequestedImage();
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

// Keep map requests responsive while an ADS-B request is in flight.
void adsbFetchTask(void*) {
  // Give the first map request a head start before the TLS handshake uses RAM.
  constexpr unsigned long kInitialDelayMs = 750;
  unsigned long last_adsb_ms = millis() - config::kAdsbFetchIntervalMs +
                              (g_map_task_started ? kInitialDelayMs : 0);
  bool adsb_started = false;
  for (;;) {
    if (WiFi.status() == WL_CONNECTED) {
      if (!g_map_task_started) {
        services::radar_map::fetchRequestedImage();
      }
      if (millis() - last_adsb_ms >= config::kAdsbFetchIntervalMs) {
        services::adsb::fetchUpdate(services::location::lat(),
                                    services::location::lon());
        last_adsb_ms = millis();
        adsb_started = true;
      }
      if (adsb_started) {
        services::weather::fetchRequested();
      }
    }
    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
#if ARDUINO_USB_CDC_ON_BOOT
  delay(500);
#endif
  Serial.println();
  Serial.println("Plane Radar");

  bootButtonInit();
  displayInit();
  if (wifiShowsSetupScreenOnBoot()) {
    statusScreenPortal();
  } else {
    statusScreenStarting();
  }
  services::location::init();
  services::radar_map::init();
  ui::radar::rangeInit();
  services::adsb::init();

  if (wifiSetupConnect()) {
    showRadarIfConnected();
  }

#if PLANE_RADAR_HAS_TOUCH
  touchInputInit();
#endif
  // Both network tasks share core 0 with the UI on the ESP32-C3.
  g_map_task_started = xTaskCreatePinnedToCore(
      mapFetchTask, "map", 8192, nullptr, 1, nullptr, 0) == pdPASS;
  xTaskCreatePinnedToCore(adsbFetchTask, "adsb", 16384, nullptr, 1, nullptr, 0);
}

void loop() {
  handleControls();
  wifiLoop();

  if (WiFi.status() != WL_CONNECTED) {
    if (g_radar_visible) {
      Serial.println("WiFi lost — will reconnect");
      g_radar_visible = false;
    }

    if (g_wifi_down_since == 0) {
      g_wifi_down_since = millis();
    }

    const unsigned long down_ms = millis() - g_wifi_down_since;
    if (down_ms >= config::kWifiDownGraceMs &&
        millis() - g_last_reconnect_ms >= config::kWifiReconnectIntervalMs) {
      g_last_reconnect_ms = millis();
      if (wifiReconnect()) {
        g_wifi_down_since = 0;
        showRadarIfConnected();
      }
    }
  } else {
    g_wifi_down_since = 0;
    if (!g_radar_visible) {
      showRadarIfConnected();
    } else if (millis() - g_last_redraw_ms >= config::kRadarRedrawIntervalMs) {
      // Draw extrapolated positions between ADS-B updates.
      g_last_redraw_ms = millis();
      ui::radarDisplayRefreshAircraft();
    }
  }

#if PLANE_RADAR_HAS_TOUCH
  if (touchInputIsBuffered()) {
    return;  // Waiting for input already yields to the network tasks.
  }
#endif
  delay(10);
}

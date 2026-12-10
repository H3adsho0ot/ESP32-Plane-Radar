#include "services/radar_weather.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>

#include <cmath>
#include <cstdio>

#include "services/http_body_framing.h"
#include "services/http_socket_source.h"

namespace services::weather {
namespace {

// Let's Encrypt's ISRG Root X1 and X2, used by api.open-meteo.com.
constexpr char kRootCa[] = R"PEM(-----BEGIN CERTIFICATE-----
MIIFazCCA1OgAwIBAgIRAIIQz7DSQONZRGPgu2OCiwAwDQYJKoZIhvcNAQELBQAw
TzELMAkGA1UEBhMCVVMxKTAnBgNVBAoTIEludGVybmV0IFNlY3VyaXR5IFJlc2Vh
cmNoIEdyb3VwMRUwEwYDVQQDEwxJU1JHIFJvb3QgWDEwHhcNMTUwNjA0MTEwNDM4
WhcNMzUwNjA0MTEwNDM4WjBPMQswCQYDVQQGEwJVUzEpMCcGA1UEChMgSW50ZXJu
ZXQgU2VjdXJpdHkgUmVzZWFyY2ggR3JvdXAxFTATBgNVBAMTDElTUkcgUm9vdCBY
MTCCAiIwDQYJKoZIhvcNAQEBBQADggIPADCCAgoCggIBAK3oJHP0FDfzm54rVygc
h77ct984kIxuPOZXoHj3dcKi/vVqbvYATyjb3miGbESTtrFj/RQSa78f0uoxmyF+
0TM8ukj13Xnfs7j/EvEhmkvBioZxaUpmZmyPfjxwv60pIgbz5MDmgK7iS4+3mX6U
A5/TR5d8mUgjU+g4rk8Kb4Mu0UlXjIB0ttov0DiNewNwIRt18jA8+o+u3dpjq+sW
T8KOEUt+zwvo/7V3LvSye0rgTBIlDHCNAymg4VMk7BPZ7hm/ELNKjD+Jo2FR3qyH
B5T0Y3HsLuJvW5iB4YlcNHlsdu87kGJ55tukmi8mxdAQ4Q7e2RCOFvu396j3x+UC
B5iPNgiV5+I3lg02dZ77DnKxHZu8A/lJBdiB3QW0KtZB6awBdpUKD9jf1b0SHzUv
KBds0pjBqAlkd25HN7rOrFleaJ1/ctaJxQZBKT5ZPt0m9STJEadao0xAH0ahmbWn
OlFuhjuefXKnEgV4We0+UXgVCwOPjdAvBbI+e0ocS3MFEvzG6uBQE3xDk3SzynTn
jh8BCNAw1FtxNrQHusEwMFxIt4I7mKZ9YIqioymCzLq9gwQbooMDQaHWBfEbwrbw
qHyGO0aoSCqI3Haadr8faqU9GY/rOPNk3sgrDQoo//fb4hVC1CLQJ13hef4Y53CI
rU7m2Ys6xt0nUW7/vGT1M0NPAgMBAAGjQjBAMA4GA1UdDwEB/wQEAwIBBjAPBgNV
HRMBAf8EBTADAQH/MB0GA1UdDgQWBBR5tFnme7bl5AFzgAiIyBpY9umbbjANBgkq
hkiG9w0BAQsFAAOCAgEAVR9YqbyyqFDQDLHYGmkgJykIrGF1XIpu+ILlaS/V9lZL
ubhzEFnTIZd+50xx+7LSYK05qAvqFyFWhfFQDlnrzuBZ6brJFe+GnY+EgPbk6ZGQ
3BebYhtF8GaV0nxvwuo77x/Py9auJ/GpsMiu/X1+mvoiBOv/2X/qkSsisRcOj/KK
NFtY2PwByVS5uCbMiogziUwthDyC3+6WVwW6LLv3xLfHTjuCvjHIInNzktHCgKQ5
ORAzI4JMPJ+GslWYHb4phowim57iaztXOoJwTdwJx4nLCgdNbOhdjsnvzqvHu7Ur
TkXWStAmzOVyyghqpZXjFaH3pO3JLF+l+/+sKAIuvtd7u+Nxe5AW0wdeRlN8NwdC
jNPElpzVmbUq4JUagEiuTDkHzsxHpFKVK7q4+63SM1N95R1NbdWhscdCb+ZAJzVc
oyi3B43njTOQ5yOf+1CceWxG1bQVs5ZufpsMljq4Ui0/1lvh+wjChP4kqKOJ2qxq
4RgqsahDYVvTH9w7jXbyLeiNdd8XM2w9U/t7y0Ff/9yi0GE44Za4rF2LN9d11TPA
mRGunUHBcnWEvgJBQl9nJEiU0Zsnvgc/ubhPgXRR4Xq37Z0j4r7g1SgEEzwxA57d
emyPxgcYxn/eR44/KJ4EBs+lVDR3veyJm+kXQ99b21/+jh5Xos1AnX5iItreGCc=
-----END CERTIFICATE-----
-----BEGIN CERTIFICATE-----
MIICGzCCAaGgAwIBAgIQQdKd0XLq7qeAwSxs6S+HUjAKBggqhkjOPQQDAzBPMQsw
CQYDVQQGEwJVUzEpMCcGA1UEChMgSW50ZXJuZXQgU2VjdXJpdHkgUmVzZWFyY2gg
R3JvdXAxFTATBgNVBAMTDElTUkcgUm9vdCBYMjAeFw0yMDA5MDQwMDAwMDBaFw00
MDA5MTcxNjAwMDBaME8xCzAJBgNVBAYTAlVTMSkwJwYDVQQKEyBJbnRlcm5ldCBT
ZWN1cml0eSBSZXNlYXJjaCBHcm91cDEVMBMGA1UEAxMMSVNSRyBSb290IFgyMHYw
EAYHKoZIzj0CAQYFK4EEACIDYgAEzZvVn4CDCuwJSvMWSj5cz3es3mcFDR0HttwW
+1qLFNvicWDEukWVEYmO6gbf9yoWHKS5xcUy4APgHoIYOIvXRdgKam7mAHf7AlF9
ItgKbppbd9/w+kHsOdx1ymgHDB/qo0IwQDAOBgNVHQ8BAf8EBAMCAQYwDwYDVR0T
AQH/BAUwAwEB/zAdBgNVHQ4EFgQUfEKWrt5LSDv6kviejM9ti6lyN5UwCgYIKoZI
zj0EAwMDaAAwZQIwe3lORlCEwkSHRhtFcP9Ymd70/aTSVaYgLXTWNLxBo1BfASdW
tL4ndQavEi51mI38AjEAi/V3bNTIZargCyzuFJ0nN6T5U6VR5CmD1/iQMVtCnwr1
/q4AaOeMSQ+2b1tbFfLn
-----END CERTIFICATE-----
)PEM";

constexpr unsigned long kFreshMs = 5 * 60 * 1000UL;
constexpr unsigned long kRetryMs = 15 * 1000UL;
constexpr unsigned long kVisibleMs = 30 * 60 * 1000UL;
constexpr uint16_t kRequestTimeoutMs = 4000;
constexpr unsigned long kHandshakeTimeoutSec = 30;
portMUX_TYPE s_lock = portMUX_INITIALIZER_UNLOCKED;
Current s_current;
double s_latitude = 0;
double s_longitude = 0;
uint32_t s_request_id = 0;
bool s_pending = false;
bool s_request_active = false;
unsigned long s_updated_ms = 0;
unsigned long s_completed_ms = 0;
unsigned long s_refresh_after_ms = 0;

bool hasRecentWeather(unsigned long now) {
  return s_current.status == Status::Ready && now - s_updated_ms < kVisibleMs;
}

Current download(double latitude, double longitude) {
  Current result;
  result.status = Status::Failed;
  char url[256];
  snprintf(url, sizeof(url),
           "https://api.open-meteo.com/v1/forecast?latitude=%.3f&longitude=%.3f"
           "&current=temperature_2m,relative_humidity_2m,weather_code,wind_speed_10m"
           "&hourly=precipitation_probability&forecast_hours=3&timeformat=unixtime",
           latitude, longitude);
  services::http::CooperativeTlsClient client;
  client.setCACert(kRootCa);
  client.setHandshakeTimeout(kHandshakeTimeoutSec);
  HTTPClient http;
  http.setConnectTimeout(5000);
  http.setTimeout(kRequestTimeoutMs);
  // HTTP/1.0 lets the JSON parser read the response body directly from the stream.
  http.useHTTP10(true);
  if (!http.begin(client, url)) {
    return result;
  }
  Serial.println("weather: requesting current conditions");
  const unsigned long started_ms = millis();
  const int status = http.GET();
  if (status != HTTP_CODE_OK || http.getSize() > 2048) {
    char tls_details[96]{};
    const int tls_error = client.lastError(tls_details, sizeof(tls_details));
    Serial.printf("weather: HTTP %d after %lu ms, TLS %d %s, free heap %u, largest block %u\n",
                  status, millis() - started_ms, tls_error, tls_details,
                  ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    return result;
  }

  JsonDocument filter;
  JsonObject fields = filter["current"].to<JsonObject>();
  fields["temperature_2m"] = true;
  fields["wind_speed_10m"] = true;
  fields["relative_humidity_2m"] = true;
  fields["weather_code"] = true;
  fields["time"] = true;
  JsonObject forecast = filter["hourly"].to<JsonObject>();
  forecast["time"] = true;
  forecast["precipitation_probability"] = true;
  WiFiClient* stream = http.getStreamPtr();
  if (stream == nullptr) {
    return result;
  }
  services::http::PollingSocketSource source(http, *stream, kRequestTimeoutMs);
  services::http::BodyFramer response(source, services::http::BodyFraming::kIdentity,
                                     http.getSize());
  JsonDocument body;
  if (deserializeJson(body, response, DeserializationOption::Filter(filter))) {
    Serial.println("weather: invalid response");
    return result;
  }
  const JsonObjectConst current = body["current"].as<JsonObjectConst>();
  const float temperature = current["temperature_2m"] | NAN;
  const float wind = current["wind_speed_10m"] | NAN;
  const int humidity = current["relative_humidity_2m"] | -1;
  const int code = current["weather_code"] | -1;
  if (!std::isfinite(temperature) || !std::isfinite(wind) || wind < 0 ||
      humidity < 0 || humidity > 100 || code < 0 || code > 99) {
    Serial.println("weather: incomplete current conditions");
    return result;
  }
  result.status = Status::Ready;
  result.temperature_c = temperature;
  result.wind_kmh = wind;
  result.humidity_percent = static_cast<uint8_t>(humidity);
  result.weather_code = static_cast<uint8_t>(code);

  // Open-Meteo's hourly timestamp marks the end of the accumulation window.
  const uint32_t current_time = current["time"] | 0U;
  const auto ends = body["hourly"]["time"].as<JsonArrayConst>();
  const auto probabilities = body["hourly"]["precipitation_probability"].as<JsonArrayConst>();
  size_t used = 0;
  for (size_t i = 0; i < ends.size() && used < kPrecipitationHours; ++i) {
    const uint32_t end = ends[i] | 0U;
    const int percent = probabilities[i] | -1;
    if (end > current_time && percent >= 0 && percent <= 100) {
      auto& hour = result.precipitation[used++];
      hour.end_time = end;
      hour.percent = static_cast<uint8_t>(percent);
    }
  }
  return result;
}

}  // namespace

bool request(double latitude, double longitude) {
  const auto now = millis();
  portENTER_CRITICAL(&s_lock);
  const bool same_location = latitude == s_latitude && longitude == s_longitude;
  const bool due = !s_request_active && now - s_completed_ms >= s_refresh_after_ms;
  const bool scheduled = !same_location || due;
  if (scheduled) {
    s_latitude = latitude;
    s_longitude = longitude;
    ++s_request_id;
    if (!same_location || !hasRecentWeather(now)) {
      s_current = {};
      s_current.status = Status::Loading;
    }
    s_request_active = true;
    s_pending = true;
  }
  portEXIT_CRITICAL(&s_lock);
  return scheduled;
}

bool requestActive() {
  portENTER_CRITICAL(&s_lock);
  const bool active = s_request_active;
  portEXIT_CRITICAL(&s_lock);
  return active;
}

Current snapshot(double latitude, double longitude) {
  portENTER_CRITICAL(&s_lock);
  const Current current = latitude == s_latitude && longitude == s_longitude
      ? s_current : Current{};
  portEXIT_CRITICAL(&s_lock);
  return current;
}

void fetchRequested() {
  portENTER_CRITICAL(&s_lock);
  const bool pending = s_pending;
  const double latitude = s_latitude;
  const double longitude = s_longitude;
  const uint32_t request_id = s_request_id;
  s_pending = false;
  portEXIT_CRITICAL(&s_lock);
  if (!pending) {
    return;
  }

#if CONFIG_IDF_TARGET_ESP32
  // Let the idle task run during the mbedTLS key exchange, which can run for
  // several seconds without yielding on the original ESP32.
  const UBaseType_t priority = uxTaskPriorityGet(nullptr);
  vTaskPrioritySet(nullptr, tskIDLE_PRIORITY);
#endif
  const Current current = download(latitude, longitude);
#if CONFIG_IDF_TARGET_ESP32
  vTaskPrioritySet(nullptr, priority);
#endif
  const auto now = millis();
  portENTER_CRITICAL(&s_lock);
  if (request_id == s_request_id) {
    const bool succeeded = current.status == Status::Ready;
    if (succeeded) {
      s_current = current;
      s_updated_ms = now;
    } else if (!hasRecentWeather(now)) {
      s_current = current;
    }
    s_completed_ms = now;
    s_refresh_after_ms = succeeded ? kFreshMs : kRetryMs;
    s_request_active = false;
  }
  portEXIT_CRITICAL(&s_lock);
  if (current.status == Status::Ready) {
    Serial.println(current.precipitation[0].end_time
        ? "weather: current conditions loaded with precipitation forecast"
        : "weather: current conditions loaded");
  }
}

}  // namespace services::weather

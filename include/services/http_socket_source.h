#pragma once

#include <Arduino.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>

#include <algorithm>

namespace services::http {

class CooperativeTlsClient : public WiFiClientSecure {
 public:
  using WiFiClientSecure::read;

  int read() override {
    const int value = WiFiClientSecure::read();
    if (value < 0) {
      // Arduino Stream::timedRead polls read() without yielding while it
      // waits for a byte. HTTPClient uses it even before the body is available.
      vTaskDelay(1);
    }
    return value;
  }
};

// Supplies the raw HTTP body to BodyFramer without blocking on Stream::readBytes.
class PollingSocketSource {
 public:
  PollingSocketSource(HTTPClient& http, WiFiClient& stream, unsigned long timeout_ms,
                      void (*poll)() = nullptr)
      : http_(http), stream_(stream), started_ms_(millis()),
        timeout_ms_(timeout_ms), poll_(poll) {}

  int read() {
    if (position_ == length_ && !refill()) {
      return -1;
    }
    return buffer_[position_++];
  }

 private:
  bool refill() {
    position_ = length_ = 0;
    while (millis() - started_ms_ < timeout_ms_) {
      if (poll_) {
        poll_();
      }
      const int available = stream_.available();
      if (available > 0) {
        const size_t count = std::min(static_cast<size_t>(available), sizeof(buffer_));
        const int received = stream_.read(buffer_, count);
        if (received > 0) {
          length_ = static_cast<size_t>(received);
          vTaskDelay(1);
          return true;
        }
      }
      if (!http_.connected() && stream_.available() <= 0) {
        break;
      }
      vTaskDelay(1);
    }
    return false;
  }

  HTTPClient& http_;
  WiFiClient& stream_;
  unsigned long started_ms_;
  unsigned long timeout_ms_;
  void (*poll_)();
  uint8_t buffer_[512];
  size_t position_ = 0;
  size_t length_ = 0;
};

}  // namespace services::http

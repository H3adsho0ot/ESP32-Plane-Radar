#include "hardware/touch_input.h"

#include "hardware/board_config.h"

#if PLANE_RADAR_HAS_TOUCH
#include <Arduino.h>

#include "config.h"

#if PLANE_RADAR_TOUCH_DRIVER == PLANE_RADAR_TOUCH_CST816S
#include <CST816S.h>
#include <Wire.h>
#elif PLANE_RADAR_TOUCH_DRIVER == PLANE_RADAR_TOUCH_XPT2046
#include <algorithm>
#include "hardware/display.h"
#endif

namespace {

struct TouchSample {
  int x;
  int y;
  bool down = false;
  bool contact = false;
  bool released = false;
  bool click = false;
  bool swipe = false;
  TouchAction swipe_direction = TouchAction::None;
};

QueueHandle_t g_touch_events = nullptr;
TaskHandle_t g_touch_task = nullptr;

struct TouchPress {
  bool tracking = false;
  bool consumed = false;
  bool moved = false;
  int x = 0;
  int y = 0;
  int dx = 0;
  int dy = 0;
  uint32_t sequence = 0;
  unsigned long started_ms = 0;
  unsigned long last_contact_ms = 0;
  unsigned long last_action_ms = 0;

  bool update(const TouchSample& touch, unsigned long now, TouchEvent& result) {
    constexpr unsigned long kMissedReleaseMs = 110;
    constexpr unsigned long kDebounceMs = 55;
    constexpr int kTapSlop = 14;
    constexpr int kSwipeDistance = 35;
    constexpr unsigned long kMaxTapMs = 500;
    const bool valid = touch.x >= 0 && touch.x < config::kDisplayWidth &&
                       touch.y >= 0 && touch.y < config::kDisplayHeight;
    const bool contact = valid && touch.contact;
    const bool finished = touch.released || touch.click;
    if (!contact && !finished && !touch.swipe) {
      return false;
    }
    const bool idle = now - last_contact_ms >= kMissedReleaseMs;
    if (!tracking && idle) {
      consumed = false;
    }
    const bool begin = contact && (!tracking || (touch.down && idle));
    if (begin) {
      tracking = true;
      consumed = false;
      moved = false;
      x = touch.x;
      y = touch.y;
      dx = dy = 0;
      started_ms = now;
      ++sequence;
    }
    if (tracking && valid) {
      dx = touch.x - x;
      dy = touch.y - y;
      moved = moved || dx * dx + dy * dy > kTapSlop * kTapSlop;
    }

    TouchAction action = TouchAction::None;
    const bool vertical = tracking && 2 * abs(dy) >= 3 * abs(dx);
    if (touch.swipe && !consumed) {
      if (vertical && abs(dy) >= kTapSlop) {
        action = dy > 0 ? TouchAction::SwipeDown : TouchAction::SwipeUp;
      } else {
        action = touch.swipe_direction;
      }
      consumed = true;
    } else if (finished && !consumed) {
      if (vertical && abs(dy) >= kSwipeDistance) {
        action = dy > 0 ? TouchAction::SwipeDown : TouchAction::SwipeUp;
      } else if ((tracking && !moved && now - started_ms <= kMaxTapMs) ||
                 (!tracking && valid && touch.click)) {
        action = TouchAction::Tap;
      }
    }

    last_contact_ms = now;
    if (action != TouchAction::None && !tracking) {
      ++sequence;
    }
    result = {action, tracking ? x : touch.x, tracking ? y : touch.y, sequence};
    if (finished) {
      tracking = false;
      consumed = true;
    }
    if (action == TouchAction::None || now - last_action_ms < kDebounceMs) {
      if (begin) {
        result.action = TouchAction::Begin;
      }
      return begin;
    }
    last_action_ms = now;
    return true;
  }
};

TouchPress g_touch_press;

#if PLANE_RADAR_TOUCH_DRIVER == PLANE_RADAR_TOUCH_CST816S
CST816S g_touch(board::kTouch.sda, board::kTouch.scl,
               board::kTouch.reset, board::kTouch.interrupt);

bool readSample(TouchSample& sample, unsigned long) {
  if (!g_touch.available()) {
    return false;
  }
  constexpr uint8_t kDown = 0;
  constexpr uint8_t kUp = 1;
  constexpr uint8_t kContact = 2;
  const auto& data = g_touch.data;
  const bool zero = data.x == 0 && data.y == 0;
  sample = {zero ? -1 : data.x, zero ? -1 : data.y};
  sample.down = data.event == kDown;
  sample.contact = data.points == 1 && (sample.down || data.event == kContact);
  sample.released = data.event == kUp;
  sample.click = data.gestureID == SINGLE_CLICK;
  sample.swipe = data.gestureID >= SWIPE_UP && data.gestureID <= SWIPE_RIGHT;
  // This controller reports the vertical gesture IDs reversed.
  if (data.gestureID == SWIPE_UP) {
    sample.swipe_direction = TouchAction::SwipeDown;
  } else if (data.gestureID == SWIPE_DOWN) {
    sample.swipe_direction = TouchAction::SwipeUp;
  }
  return true;
}

void IRAM_ATTR notifyTouchTask() {
  BaseType_t woken = pdFALSE;
  vTaskNotifyGiveFromISR(g_touch_task, &woken);
  if (woken) {
    portYIELD_FROM_ISR();
  }
}

void initController() {
  if (g_touch_events) {
    g_touch.attachUserInterrupt(notifyTouchTask);
  }
  g_touch.begin(RISING);
  g_touch.disable_auto_sleep();
  constexpr uint8_t kIrqControl = 0xFA;
  constexpr uint8_t kTouchChangeAndGestureIrqs = 0x70;
  Wire.beginTransmission(CST816S_ADDRESS);
  Wire.write(kIrqControl);
  Wire.write(kTouchChangeAndGestureIrqs);
  if (Wire.endTransmission() != 0) {
    Serial.println("touch: using controller default interrupt mode");
  }
}
#elif PLANE_RADAR_TOUCH_DRIVER == PLANE_RADAR_TOUCH_XPT2046
bool readSample(TouchSample& sample, unsigned long now) {
  static bool pressed = false;
  static bool started_inside = false;
  static int last_x = 0;
  static int last_y = 0;
  static unsigned long last_contact_ms = 0;
  constexpr unsigned long kReleaseGraceMs = 20;
  int x, y;
  if (tft.readTouch(x, y)) {
    const bool down = !pressed;
    pressed = true;
    last_contact_ms = now;
    if (down) {
      started_inside = x >= 0 && x < config::kDisplayWidth &&
                       y >= 0 && y < config::kDisplayHeight;
    }
    if (started_inside) {
      last_x = std::clamp(x, 0, config::kDisplayWidth - 1);
      last_y = std::clamp(y, 0, config::kDisplayHeight - 1);
      sample = {last_x, last_y, down, true};
      return true;
    }
  } else if (pressed && now - last_contact_ms >= kReleaseGraceMs) {
    pressed = false;
    if (started_inside) {
      sample = {last_x, last_y};
      sample.released = true;
      return true;
    }
  }
  return false;
}
#endif

bool readTouchEvent(TouchEvent& event) {
  TouchSample sample{};
  const auto now = millis();
  return readSample(sample, now) && g_touch_press.update(sample, now, event);
}

void touchTask(void*) {
  for (;;) {
#if PLANE_RADAR_TOUCH_DRIVER == PLANE_RADAR_TOUCH_CST816S
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
#else
    vTaskDelay(pdMS_TO_TICKS(10));
#endif
    TouchEvent event{};
    if (readTouchEvent(event)) {
      xQueueSend(g_touch_events, &event, 0);
    }
  }
}

}  // namespace

void touchInputInit() {
  g_touch_events = xQueueCreate(8, sizeof(TouchEvent));
  if (g_touch_events &&
      xTaskCreate(touchTask, "touch", 4096, nullptr, 2, &g_touch_task) != pdPASS) {
    vQueueDelete(g_touch_events);
    g_touch_events = nullptr;
  }
#if PLANE_RADAR_TOUCH_DRIVER == PLANE_RADAR_TOUCH_CST816S
  initController();
#endif
  Serial.println(g_touch_events ? "touch: capture task ready" : "touch: polling fallback");
}

bool touchInputRead(TouchEvent& event, unsigned long wait_ms) {
  return g_touch_events
      ? xQueueReceive(g_touch_events, &event, pdMS_TO_TICKS(wait_ms)) == pdTRUE
      : readTouchEvent(event);
}

bool touchInputIsBuffered() {
  return g_touch_events != nullptr;
}
#endif

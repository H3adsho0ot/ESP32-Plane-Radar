#pragma once

#include <cstdint>

enum class TouchAction : uint8_t { None, Begin, Tap, SwipeDown, SwipeUp };

struct TouchEvent {
  TouchAction action;
  int x;
  int y;
  uint32_t sequence;
};

void touchInputInit();
bool touchInputRead(TouchEvent& event, unsigned long wait_ms);
bool touchInputIsBuffered();

#pragma once

#define LGFX_USE_V1
#include <LovyanGFX.hpp>

#include <mutex>
#include <type_traits>

#include "config.h"
#include "hardware/board_config.h"

class LGFX : public lgfx::LGFX_Device {
  using ILI9341Panel = std::conditional_t<board::kDisplay.driver == board::Panel::ILI9341_2,
                                         lgfx::Panel_ILI9341_2, lgfx::Panel_ILI9341>;
  using DisplayPanel = std::conditional_t<board::kDisplay.driver == board::Panel::GC9A01,
                                          lgfx::Panel_GC9A01, ILI9341Panel>;
  lgfx::Bus_SPI bus_;
  DisplayPanel panel_;
  bool radar_viewport_ = false;
#if PLANE_RADAR_HAS_BACKLIGHT
  lgfx::Light_PWM light_;
#endif
#if PLANE_RADAR_TOUCH_DRIVER == PLANE_RADAR_TOUCH_XPT2046
  lgfx::Touch_XPT2046 touch_;
  std::mutex viewport_mutex_;
#endif

public:
  LGFX() {
    constexpr auto display = board::kDisplay;
    {
      auto cfg = bus_.config();
      cfg.spi_host = display.spi_host;
      cfg.freq_write = display.write_hz;
      cfg.pin_sclk = display.sclk;
      cfg.pin_mosi = display.mosi;
      cfg.pin_miso = display.miso;
      cfg.pin_dc = display.dc;
      cfg.spi_3wire = display.miso < 0;
      bus_.config(cfg);
      panel_.setBus(&bus_);
    }
    {
      auto cfg = panel_.config();
      cfg.memory_width = cfg.panel_width = display.width;
      cfg.memory_height = cfg.panel_height = display.height;
      cfg.offset_rotation = display.mount_rotation;
      cfg.pin_cs = display.cs;
      cfg.pin_rst = display.reset;
      cfg.invert = display.invert;
      cfg.rgb_order = display.rgb_order;
      cfg.readable = display.miso >= 0;
#if PLANE_RADAR_HAS_TOUCH
      cfg.bus_shared = false;
#endif
      panel_.config(cfg);
    }
#if PLANE_RADAR_HAS_BACKLIGHT
    {
      auto cfg = light_.config();
      cfg.pin_bl = board::kBacklight.pin;
      cfg.invert = board::kBacklight.inverted;
      cfg.freq = board::kBacklight.pwm_hz;
      cfg.pwm_channel = board::kBacklight.pwm_channel;
      light_.config(cfg);
      panel_.setLight(&light_);
    }
#endif
#if PLANE_RADAR_TOUCH_DRIVER == PLANE_RADAR_TOUCH_XPT2046
    {
      constexpr auto touch = board::kTouch;
      auto cfg = touch_.config();
      cfg.spi_host = touch.spi_host;
      cfg.pin_sclk = touch.sclk;
      cfg.pin_mosi = touch.mosi;
      cfg.pin_miso = touch.miso;
      cfg.pin_cs = touch.cs;
      cfg.bus_shared = false;
      cfg.x_min = touch.x_min;
      cfg.x_max = touch.x_max;
      cfg.y_min = touch.y_min;
      cfg.y_max = touch.y_max;
      cfg.offset_rotation = touch.rotation_offset;
      touch_.config(cfg);
      panel_.setTouch(&touch_);
    }
#endif
    setPanel(&panel_);
  }

  void initDisplay() {
    init();
    setRotation(board::kDisplay.rotation);
    setPivot(width() / 2, height() / 2);
  }

  bool setRadarViewport(bool enabled) {
    constexpr auto display = board::kDisplay;
    constexpr int radar_width = config::kDisplayWidth;
    constexpr int radar_height = config::kDisplayHeight;
    static_assert(radar_width <= display.width && radar_height <= display.height);
    if ((radar_width == display.width && radar_height == display.height) ||
        radar_viewport_ == enabled) {
      return false;
    }

    if (enabled) {
      // Clear the margins before clipping them out, keeping the radar frame visible.
      const int x = (width() - radar_width) / 2;
      const int y = (height() - radar_height) / 2;
      fillRect(0, 0, x, height(), config::kColorBlack);
      fillRect(x + radar_width, 0, width() - x - radar_width, height(), config::kColorBlack);
      fillRect(x, 0, radar_width, y, config::kColorBlack);
      fillRect(x, y + radar_height, radar_width, height() - y - radar_height, config::kColorBlack);
    }
#if PLANE_RADAR_TOUCH_DRIVER == PLANE_RADAR_TOUCH_XPT2046
    const std::lock_guard<std::mutex> lock(viewport_mutex_);
#endif
    auto cfg = panel_.config();
    cfg.panel_width = enabled ? radar_width : display.width;
    cfg.panel_height = enabled ? radar_height : display.height;
    cfg.offset_x = (display.width - cfg.panel_width) / 2;
    cfg.offset_y = (display.height - cfg.panel_height) / 2;
    panel_.config(cfg);
#if PLANE_RADAR_TOUCH_DRIVER == PLANE_RADAR_TOUCH_XPT2046
    // Map the active native display edges to the original touch calibration.
    constexpr auto touch = board::kTouch;
    const auto raw = [](int start, int end, int pixel, int size) {
      return static_cast<uint16_t>(start + (end - start) * pixel / (size - 1));
    };
    auto touch_cfg = touch_.config();
    touch_cfg.x_min = raw(touch.x_min, touch.x_max, cfg.offset_x, display.width);
    touch_cfg.x_max = raw(touch.x_min, touch.x_max, cfg.offset_x + cfg.panel_width - 1, display.width);
    touch_cfg.y_min = raw(touch.y_min, touch.y_max, cfg.offset_y, display.height);
    touch_cfg.y_max = raw(touch.y_min, touch.y_max, cfg.offset_y + cfg.panel_height - 1, display.height);
    touch_.config(touch_cfg);
    panel_.touchCalibrate();
#endif
    setRotation(display.rotation);
    setPivot(width() / 2, height() / 2);
    radar_viewport_ = enabled;
    return true;
  }

#if PLANE_RADAR_TOUCH_DRIVER == PLANE_RADAR_TOUCH_XPT2046
  bool readTouch(int& x, int& y) {
    // Touch has a dedicated bus and can be sampled while the display is redrawn.
    const std::lock_guard<std::mutex> lock(viewport_mutex_);
    lgfx::touch_point_t point{};
    if (!touch_.getTouchRaw(&point, 1)) {
      return false;
    }
    panel_.convertRawXY(&point, 1);
    // Keep input coordinates relative to the radar when status screens are full size.
    x = point.x - (width() - config::kDisplayWidth) / 2;
    y = point.y - (height() - config::kDisplayHeight) / 2;
    return true;
  }
#endif
};

#pragma once

#include <cstdint>
#include <driver/spi_common.h>

#define PLANE_RADAR_BOARD_SUPERMINI 1
#define PLANE_RADAR_BOARD_2424S012C 2
#define PLANE_RADAR_BOARD_2432S028R 3

#define PLANE_RADAR_TOUCH_NONE 0
#define PLANE_RADAR_TOUCH_CST816S 1
#define PLANE_RADAR_TOUCH_XPT2046 2

#ifndef PLANE_RADAR_BOARD
#define PLANE_RADAR_BOARD PLANE_RADAR_BOARD_SUPERMINI
#endif

namespace board {

enum class Panel { GC9A01, ILI9341, ILI9341_2 };

struct Display {
  Panel driver;
  int width;
  int height;
  uint8_t rotation;
  uint8_t mount_rotation;
  int sclk;
  int mosi;
  int miso;
  int dc;
  int cs;
  int reset;
  bool invert;
  bool rgb_order;
  bool swap_aircraft_red_blue;
  spi_host_device_t spi_host = SPI2_HOST;
  uint32_t write_hz = 40000000;
};

struct Backlight {
  int pin;
  bool inverted = false;
  uint8_t pwm_channel = 0;
  uint32_t pwm_hz = 5000;
};

struct I2cTouch {
  int sda;
  int scl;
  int reset;
  int interrupt;
};

struct SpiTouch {
  int sclk;
  int mosi;
  int miso;
  int cs;
  int x_min;
  int x_max;
  int y_min;
  int y_max;
  uint8_t rotation_offset = 0;
  int spi_host = -1;  // Software SPI on dedicated touch pins.
};

#if PLANE_RADAR_BOARD == PLANE_RADAR_BOARD_SUPERMINI
#define PLANE_RADAR_TOUCH_DRIVER PLANE_RADAR_TOUCH_NONE
#define PLANE_RADAR_HAS_BACKLIGHT 0
inline constexpr int kBootPin = 9;
inline constexpr Display kDisplay{
    Panel::GC9A01, /*width=*/240, /*height=*/240, /*rotation=*/0, /*mount_rotation=*/0,
    /*sclk=*/4, /*mosi=*/3, /*miso=*/-1, /*dc=*/10, /*cs=*/1, /*reset=*/0,
    /*invert=*/true, /*rgb_order=*/true, /*swap_aircraft_red_blue=*/true};
#elif PLANE_RADAR_BOARD == PLANE_RADAR_BOARD_2424S012C
#define PLANE_RADAR_TOUCH_DRIVER PLANE_RADAR_TOUCH_CST816S
#define PLANE_RADAR_HAS_BACKLIGHT 1
inline constexpr int kBootPin = 9;
inline constexpr Display kDisplay{
    Panel::GC9A01, /*width=*/240, /*height=*/240, /*rotation=*/0, /*mount_rotation=*/0,
    /*sclk=*/6, /*mosi=*/7, /*miso=*/-1, /*dc=*/2, /*cs=*/10, /*reset=*/-1,
    /*invert=*/true, /*rgb_order=*/false, /*swap_aircraft_red_blue=*/false};
inline constexpr Backlight kBacklight{3};
inline constexpr I2cTouch kTouch{/*sda=*/4, /*scl=*/5, /*reset=*/1, /*interrupt=*/0};
#elif PLANE_RADAR_BOARD == PLANE_RADAR_BOARD_2432S028R
#define PLANE_RADAR_TOUCH_DRIVER PLANE_RADAR_TOUCH_XPT2046
#define PLANE_RADAR_HAS_BACKLIGHT 1
inline constexpr int kBootPin = 0;
// The landscape display is 320 × 240. The mirrored panel needs a different
// initialization sequence and SPI clock to address the entire display.
#ifdef PLANE_RADAR_CYD_MIRROR_X
inline constexpr Panel kCydPanel = Panel::ILI9341_2;
inline constexpr uint8_t kCydPanelRotation = 4;
inline constexpr uint8_t kCydTouchRotation = 6;
inline constexpr uint32_t kCydSpiHz = 27000000;
inline constexpr bool kCydInvert = true;
#else
inline constexpr Panel kCydPanel = Panel::ILI9341;
inline constexpr uint8_t kCydPanelRotation = 2;
inline constexpr uint8_t kCydTouchRotation = 0;
inline constexpr uint32_t kCydSpiHz = 40000000;
inline constexpr bool kCydInvert = false;
#endif
inline constexpr Display kDisplay{
    kCydPanel, /*width=*/240, /*height=*/320, /*rotation=*/1, kCydPanelRotation,
    /*sclk=*/14, /*mosi=*/13, /*miso=*/12, /*dc=*/2, /*cs=*/15, /*reset=*/-1,
    kCydInvert, /*rgb_order=*/false, /*swap_aircraft_red_blue=*/false,
    SPI2_HOST, kCydSpiHz};
inline constexpr Backlight kBacklight{21};
inline constexpr SpiTouch kTouch{
    /*sclk=*/25, /*mosi=*/32, /*miso=*/39, /*cs=*/33,
    /*x_min=*/300, /*x_max=*/3900, /*y_min=*/3700, /*y_max=*/200, kCydTouchRotation};
#else
#error Unknown PLANE_RADAR_BOARD
#endif

#define PLANE_RADAR_HAS_TOUCH (PLANE_RADAR_TOUCH_DRIVER != PLANE_RADAR_TOUCH_NONE)

}  // namespace board

#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>

#include "hardware/board_config.h"

namespace services::radar_map {

constexpr int kStyleUrlLength = 160;
constexpr int kImageSize = 240;
constexpr int kScreenWidth =
    ((board::kDisplay.rotation + board::kDisplay.mount_rotation) & 1)
        ? board::kDisplay.height : board::kDisplay.width;
constexpr bool kWideMap = kScreenWidth > kImageSize;
constexpr int kJpegWidth = kWideMap ? kScreenWidth / 2 : kImageSize;
constexpr int kJpegHeight = kWideMap ? kImageSize / 2 : kImageSize;

struct Image {
  std::unique_ptr<uint8_t[]> jpeg;
  size_t size = 0;
};

void init();
const char* styleUrl();
bool saveStyleUrl(const char* url);

// Called by the display loop. The ID changes with the source, center or range.
uint32_t request(double lat, double lon, float radius_km);
Image takeImage(uint32_t request_id);
void retryImage(uint32_t request_id);

// Called by the network task. Downloads only when the requested view changes.
void fetchRequestedImage();

}  // namespace services::radar_map

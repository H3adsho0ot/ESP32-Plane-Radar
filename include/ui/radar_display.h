#pragma once

namespace ui {

/** Draw the static sonar/radar grid (black disc, green overlay, labels). */
void radarDisplayDraw();

/** Redraw aircraft over the current radar background. */
void radarDisplayRefreshAircraft();

/** Select a displayed aircraft or dismiss its details. */
bool radarDisplayHandleTouch(int x, int y);
void radarDisplayShowWeather();
void radarDisplayDismissWeather();

}  // namespace ui

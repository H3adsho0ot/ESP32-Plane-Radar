# ESP32 Plane Radar

See nearby aircraft on a round ESP32 display or a 320 × 240 Cheap Yellow Display (CYD). Set the radar center from your browser and choose whether to show airport runways and a background map. Aircraft positions update about every five seconds. [ADS-B data from adsb.fi](https://opendata.adsb.fi/)

This fork adds Sunton and CYD board profiles, touchscreen aircraft details, a weather screen, scheduled dimming, and optional map backgrounds. [Original project by MatixYo](https://github.com/MatixYo/ESP32-Plane-Radar)

## Screenshots

| Radar with aircraft details | Weather |
| --- | --- |
| ![Plane Radar on a 320 × 240 CYD with nearby aircraft and an open flight details card](docs/screenshots/cyd-radar.png) | ![CYD weather screen showing temperature, wind, humidity and hourly precipitation probability](docs/screenshots/cyd-weather.png) |

Both views were rendered with the firmware UI at the CYD resolution using sample aircraft and weather data.

[Build and flash](#build-and-flash) · [Wi-Fi setup](#wi-fi-setup-portal) · [Optional map background](#optional-map-background) · [Original round-display case and assembly](https://makerworld.com/en/models/2872376-esp32-plane-radar-live-ads-b-on-a-round-display#profileId-3207083)

## Supported boards

| PlatformIO environment | Board | Display | Touch | BOOT GPIO |
|------------------------|-------|---------|-------|-----------|
| `supermini` (default) | ESP32-C3 Super Mini | External GC9A01, 240 × 240 | — | 9 |
| `esp32-2424s012c` | Sunton ESP32-2424S012C | GC9A01, 240 × 240 | CST816 family | 9 |
| `esp32-2432s028r` | Original Cheap Yellow Display (CYD) | ILI9341, 320 × 240 in landscape | XPT2046 | 0 |
| `esp32-2432s028r-mirror` | CYD with horizontally mirrored text on the original profile | ILI9341_2, 320 × 240 in landscape | XPT2046 | 0 |

The CYD uses the full 320 × 240 display for setup, weather and the radar map.
The radar rings keep the same size as on the 240 × 240 boards.
Some CYD revisions ship with a different display controller. Check the
controller and touch hardware against the table before choosing a profile.

Pin assignments, display controller and rotation, touch calibration,
and backlight wiring are defined in [`include/hardware/board_config.h`](include/hardware/board_config.h).
To add a board that uses a supported display and touch controller, add a
profile there and select it with `PLANE_RADAR_BOARD` in a new
[`platformio.ini`](platformio.ini) environment for the board's MCU.
Shared firmware defaults such as the radar center and night schedule are
in [`include/config.h`](include/config.h).

### Build and flash

```bash
pio run -e esp32-2432s028r
pio run -e esp32-2432s028r -t merge
```

Use the environment name for your board in both commands. The merged image
is `.pio/build/<environment>/firmware-merged.bin`. Select the board's MCU in
your flasher (ESP32 for CYD or ESP32-C3 for the other two) and write the merged
image at `0x0`. To upload directly from PlatformIO, use
`pio run -e esp32-2432s028r -t upload` with the matching environment.
For download mode, hold BOOT, press and release RST, then release BOOT.

The [ESP32-2424S012 Tasmota discussion](https://github.com/arendst/Tasmota/discussions/19487)
documents the round Sunton pinout and touch controller. The
[CYD project](https://github.com/witnessmenow/ESP32-Cheap-Yellow-Display)
documents the original ESP32-2432S028R and its variants.

## Controls (BOOT, active LOW)

| Action | Effect |
|--------|--------|
| **Short tap** | Cycle range preset (5 → 10 → 15 → 25 km); saved to flash |
| **Hold 3 s** | Clear Wi‑Fi, location, and units; reboot into setup portal |

During setup you can also hold BOOT at power-on to force a credential reset (same as the long press).

## Wi‑Fi setup portal

**First-time setup** (no saved Wi‑Fi):

1. Connect to **`PlaneRadar-Setup`**
2. Open **`http://plane-radar.local`** (preferred) or **`http://192.168.4.1`** — both are shown on the yellow setup screen; captive portal may open automatically
3. Set home Wi‑Fi, then save

**Reconfigure anytime** (after the device is on your network):

1. Open **`http://plane-radar.local`** or **`http://<device-ip>`** (e.g. from your router or serial log at boot)
2. Change Wi‑Fi, location, units, or runway overlay; save

The same portal runs on the setup AP and on the device’s LAN IP while connected to Wi‑Fi. mDNS hostname is `plane-radar` → **plane-radar.local** (`kPortalHostname` in `config.h`). Some clients resolve `.local` slowly; use the IP if needed.

**Custom fields** (stored in NVS):

| Field | Purpose |
|-------|---------|
| **Latitude / Longitude** | Radar center and ADS-B query position (defaults in `config.h` until set) |
| **Display distances in miles** | Ring scale label in **mi** instead of **km** (e.g. `6mi` vs `10km`) |
| **Show airport runways** | Major-airport runways and Bonn/Hangelar (EDKB) on the radar |
| **OpenMapTiles style URL** | Optional local TileServer GL style, for example `http://192.168.1.50:8080/styles/dark` |
| **Night mode** | Backlight dimming schedule and brightness on supported boards |

To set the radar center from your phone, copy the decimal coordinate pair from
your maps app or the linked GPS coordinate finder. On the setup page, open
**Import phone location**, paste the pair, tap **Use coordinates**, then
**Save**. If the phone is on the setup Wi-Fi without internet access, open the
GPS finder before joining that network. Browsers allow direct device location
only in a secure context, so **Use phone location** is shown only when the
browser supports it on the current page.

After a BOOT reset, the device reboots into the setup portal.

## Optional map background

The map uses the full [TileServer GL](https://tileserver-gl.readthedocs.io/en/latest/endpoints.html)
static-image service with an OpenMapTiles style. Enter the style's base URL
without `/static/` or `/style.json`. The radar requests a new map when the
center or range changes. An empty field disables the map. Map and weather
credits appear when the radar starts and are linked from the setup page.

The `map-server/` configuration serves [Fiord Color](https://openmaptiles.org/styles/fiord-color/)
adapted for the radar with blue water, gold roads and no place labels. It
uses [OpenFreeMap](https://openfreemap.org/) tiles. The host needs internet
access, and OpenFreeMap receives tile requests for the area shown on the radar.

### Run the map server with Docker

The [Map Server workflow](.github/workflows/map-server.yml) checks the radar's
JPEG endpoint and publishes a Linux image for AMD64 and ARM64 to the
[GitHub Container Registry](https://docs.github.com/en/packages/working-with-a-github-packages-registry/working-with-the-container-registry).
It runs when `map-server/` or its workflow changes on `main`, or when started
manually from **Actions → Map Server** on `main`. For a private package, sign
in on your Docker host with `docker login ghcr.io`, your GitHub username and
a personal access token (classic) with `read:packages`.

Replace `192.168.1.50` with the Docker host's LAN IP and run this on that host.
Keep port 8080 within your LAN and leave router port forwarding disabled.

```bash
docker run -d --name plane-radar-map --restart unless-stopped --pull always \
  -p 192.168.1.50:8080:8080 ghcr.io/h3adsho0ot/esp32-plane-radar-map-server:latest
```

In the ESP32 setup portal, set **OpenMapTiles style URL** to
`http://192.168.1.50:8080/styles/fiord-color`, using the same LAN IP.
To update, remove the running container with `docker rm -f plane-radar-map`
and run the same command again. The image includes the configuration and
style files.

### Run the map server with Docker Compose

Save [compose.yaml](compose.yaml) on your Docker host and run
`docker compose up -d`. The service joins the existing Docker network `proxy`
without publishing a host port. Attach your reverse proxy to the same network
and forward requests to `http://map-server:8080`.

In the ESP32 setup portal, set **OpenMapTiles style URL** to the proxy's HTTP
address followed by `/styles/fiord-color`. Keep that route available over HTTP
because the firmware requires an `http://` URL.

For a local Node.js installation, run `npm ci` in `map-server/`, followed by
`npm start -- --bind <LAN-IP>`.

Fiord Color by MapTiler and OpenMapTiles contributors, based on the
CartoDB basemap by Stamen and Paul Norman. See the [Fiord license](map-server/FIORD-LICENSE.md).
The local style points to OpenFreeMap and uses Noto Sans for labels.

## Touch controls, weather and night mode

On a touchscreen, touch an aircraft symbol to see its callsign,
type, altitude, ground speed and distance when the feed provides them.
A small icon beside the clock shows the current weather. Swipe down for the
full-screen weather page or swipe up to return to the radar. Both views use
current model data for the configured radar location from [Open-Meteo](https://open-meteo.com/).
The weather page shows the hourly precipitation probability and its ending time.
Touch the information card to close it. Touch open space to cycle the range.

The touchscreen backlight dims to 8/255 from 22:00 to 09:00 Berlin time by
default. Set the schedule and brightness under **Night mode** in the setup
portal. The slider previews the brightness on the device for ten seconds
after the last change. Save to persist the settings. A touch during scheduled
dimming brings the display to full brightness for five minutes and skips
the usual touch action.

## Radar display

### Grid

- Dark blue background, subdued green rings and crosshairs
- White **N / S / E / W** at the bezel; range label on the **east** spoke (ring 3 = ¾ of outer radius)
- White center dot

Layout and colors: `include/ui/radar_theme.h`.

### Range presets

| Ring 3 label | Outer radius (aircraft scale) |
|------------|-------------------------------|
| 5 km / 3 mi | ~6.7 km |
| 10 km / 6 mi | ~13.3 km (default) |
| 15 km / 9 mi | ~20 km |
| 25 km / 16 mi | ~33.3 km |

Preset and miles/km choice persist across reboot (`planeradar` NVS namespace).

### Runways

- Major airports from OurAirports (`large_airport`); all open runway strips in range (helipads excluded)
- Teal runway lines with one ICAO label per airport (e.g. `KJFK`); toggle in the Wi‑Fi setup portal
- Update the embedded list: `python3 scripts/build_large_airports.py`

### Aircraft

- **Inside the outer ring** — heading triangles are red for aircraft flagged as military by adsb.fi and light for other aircraft. Tap near a triangle to open its details.
- **Outside the ring** (still within ADS-B fetch) — small **red dot on the screen rim** at the correct bearing (direction cue; not distance-accurate past the ring)
- **Tags** — placed toward the **center**: west (left) → tag on the **right** of the symbol; east (right) → tag on the **left**

Zooming repositions the aircraft already in memory. An aircraft crossing inward over the outer ring changes from a red edge dot to a full symbol.

### ADS-B

- Source: `https://opendata.adsb.fi/api/v3/`
- Fetch radius is fixed at 25 km around the radar center (`kAdsbFetchRadiusKm` in `config.h`).
- Poll interval: `kAdsbFetchIntervalMs` (5 s) in `config.h`
- Ground aircraft hidden by default (`kAdsbShowGroundAircraft`)

## Configuration

Edit **`include/config.h`** for shared behavior:

| Area | Keys / notes |
|------|----------------|
| Portal | `kPortalApName`, `kPortalIp`, `kPortalHostname` / `kPortalHostUrl` (mDNS; needs `-DWM_MDNS` in `platformio.ini`) |
| Wi‑Fi timing | connect attempts, reconnect grace, portal timeout (`0` = no timeout) |
| BOOT | `kBootResetHoldMs`, `kBootTapMinMs` |
| Night mode | `kDisplayNightBrightness`, `kDisplayNightStartMinute`, `kDisplayNightEndMinute` |
| Default location | `kDefaultRadarLat`, `kDefaultRadarLon` (until portal overrides) |
| ADS-B | `kAdsbFetchRadiusKm`, `kAdsbFetchIntervalMs`, `kAdsbShowGroundAircraft` |

Range presets: `include/ui/radar_range.h` (`kRangePresets`).

## Project layout

```
include/
  config.h
  hardware/
    board_config.h
    lgfx_config.hpp
    display.h
    display_font.h
    touch_input.h
  data/
    large_airports.h
  ui/
    radar_theme.h
    radar_range.h
    radar_display.h
    runway_overlay.h
    status_screens.h
  services/
    wifi_setup.h
    radar_location.h
    adsb_client.h
    radar_map.h
    radar_weather.h
data/
  ui_font.vlw              — embedded smooth UI font (Noto Sans Bold)
map-server/                — optional TileServer GL configuration and style
scripts/
  build_large_airports.py
  merge_firmware.py
src/
  main.cpp
  data/
    large_airports_data.cpp
  hardware/
  ui/
  services/
```

## Wiring (GC9A01 ↔ ESP32-C3 Super Mini)

| Display | ESP32-C3 |
|---------|----------|
| VCC | 3V3 |
| GND | GND |
| RST | GPIO **0** |
| CS | GPIO **1** |
| DC | GPIO **10** |
| SDA (MOSI) | GPIO **3** |
| SCL (SCLK) | GPIO **4** |
| BOOT (user) | GPIO **9** |

## Super Mini USB and serial

```bash
pio run -t upload
pio device monitor
```

- PlatformIO env: **`supermini`**
- Serial: **115200** baud
- USB CDC on boot enabled in `platformio.ini` for the Super Mini

### Web-flashable release image

Single `.bin` for [esptool-js](https://espressif.github.io/esptool-js/) and similar tools (ESP32-C3, 4 MB, flash at **0x0**):

```bash
chmod +x scripts/merge-firmware.sh   # once
./scripts/merge-firmware.sh
```

Writes `release/plane-radar-merged.bin`. Skip rebuild if firmware is already built:

```bash
./scripts/merge-firmware.sh --no-build
```

Or via PlatformIO only (output: `.pio/build/supermini/firmware-merged.bin`):

```bash
pio run -e supermini
pio run -t merge -e supermini
```

Put the board in download mode (hold **BOOT**, tap **RESET**), then flash with Chrome/Edge over USB.

### CI and releases (GitHub Actions)

| Workflow | When | Output |
|----------|------|--------|
| [Build](.github/workflows/build.yml) | Push to `main` or `master`, pull request, or manual run | Artifact `plane-radar-supermini` (merged and split `.bin` files) |
| [Release](.github/workflows/release.yml) | Git tag `v*` (e.g. `v1.0.0`) | GitHub Release asset `plane-radar-v1.0.0.bin` + `.sha256` |

To ship a version users can download:

```bash
git tag v1.0.0
git push origin v1.0.0
```

The release workflow builds firmware in CI and attaches the merged image to the release. Download from **Releases** on GitHub, then flash at **0x0** (ESP32-C3, 4 MB).

Build the Sunton and CYD firmware locally with the matching PlatformIO environment above.

## Dependencies

- [LovyanGFX](https://github.com/lovyan03/LovyanGFX)
- [WiFiManager](https://github.com/tzapu/WiFiManager)
- [ArduinoJson](https://github.com/bblanchon/ArduinoJson)

## License

The firmware is available under the [MIT license](LICENSE). The map style has [separate license and attribution details](map-server/FIORD-LICENSE.md).

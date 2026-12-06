# Radio Mundial ESP32 — Project Brief

> Project context for AI coding assistants. Read this file before proposing or implementing changes.

## Working rules

1. Work on the branch explicitly selected by the project owner. Never modify `main` or publish a stable release unless explicitly requested.
2. The user-facing conversation language is Russian. Source-code comments, identifiers introduced in new code, build output, and developer documentation should be in English.
3. The firmware UI and user-facing web pages must support exactly two languages: English and Russian. English is the default language; Russian replaces the former Spanish locale.
4. Preserve compatibility with existing user settings, favourites, alarms, Wi-Fi credentials and station lists when changing persistence formats. Migrate old language value `"es"` to Russian; write new settings as `"ru"`.
5. Never invent hardware pins or specifications. Verify them against official Freenove FNK0104 documentation and schematics. If a detail cannot be verified, ask the owner.
6. Make focused, reviewable changes. For a multi-step task explicitly authorised by the owner, complete the steps in sequence and verify each relevant stage before considering the task finished.
7. Do not claim a build or hardware test succeeded unless its result has been observed. Do not flash or publish test firmware as a stable release.

## Project overview

Radio Mundial is a desktop internet radio with a colour touch world map:
tap a region, choose a country, select a station, and listen.

The project is intended for the maker community. Priorities:
- Minimal setup friction: flash the board, connect to Wi-Fi from a phone, and use the radio.
- No custom servers and no API keys.
- Clear English source code and developer documentation.
- A bilingual English/Russian user experience.

The project has its own name, logo and visual identity. Do not use another product's brand or copy its visual design.

## Hardware

- Board: Freenove ESP32-S3 CYD, 2.8-inch, SKU FNK0104.
- ESP32-S3 dual-core MCU, 240 MHz, Wi-Fi.
- 240×320 IPS capacitive touchscreen.
- Integrated audio output and speaker. Verify codec, amplifier and pin assignments from the official schematic before changing hardware code.
- Verify flash and PSRAM capacity against the exact board revision before changing memory allocation.
- Official board information: http://freenove.com/fnk0104 and Freenove's GitHub repository.
- Optional external audio: PCM5102A stereo I2S DAC for line output. The firmware should let the user choose between the built-in speaker and the external DAC.

## Architecture

### PC tools (`tools/`)

1. `build_stations.py`
   - Downloads stations from the public radio-browser.info API without an API key.
   - Filters for direct HTTP/HTTPS MP3 or AAC streams supported by the firmware; excludes HLS and DASH.
   - Applies bitrate and availability checks, sorts by popularity and limits the number of stations per country.
   - Generates compact country files and search indexes.
2. `build_maps.py`
   - Uses public Natural Earth geographic data.
   - Generates the world map, regional maps and touch-zone indexes.
3. Generated data is stored in `data/` and uploaded to the board's filesystem.

Key shared modules now use English filenames, including `include/language.h`: `settings.*`, `data.*`, `time.cpp`, `radio_time.h`, `light.*`, `alarms.*`, `time_zones.h`, `ui/battery.h`, and `ui/ui_*.cpp`. Hardware-specific implementations also use English names such as `board.h`, `touch.h`, `display_esp32.cpp`, `files_esp32.cpp`, `network_esp32.cpp`, `system_esp32.cpp`, `update_esp32.cpp` and `my_stations_usb.cpp`.

### Firmware

- PlatformIO + Arduino framework.
- LVGL provides the UI; board-specific hardware is isolated behind the HAL.
- Audio streaming uses the ESP32-audioI2S library or a verified compatible implementation.
- UI and audio work must not block each other.
- Persist user preferences and station data in NVS or the supported settings backup.
- Wi-Fi and stream reconnection must not freeze the UI.

### Main user flows

1. World map with large touch targets for regions.
2. Regional map with country touch targets.
3. Scrollable station list.
4. Player with station, country, track metadata when available, volume and playback controls.
5. Favourites, recent stations, search and random station.
6. Settings for language, Wi-Fi, LED, brightness, audio output, location, alarms and sleep.
7. First-boot Wi-Fi setup from a phone using the on-screen QR code.

## Language and persistence requirements

- Supported locale codes: `en` and `ru` only.
- First boot offers English and Русский.
- English strings are the first argument in the firmware translation macro; Russian strings are the second.
- Existing saved `"es"` values must be interpreted as Russian for backward compatibility.
- All newly saved language values must be `"en"` or `"ru"`.
- Do not delete or reset other persisted settings as part of language migration.
- Remove obsolete Spanish-only UI, web translations, manuals and screenshots once their English/Russian replacements are available.

## Build and verification

- FNK0104 firmware environment: `pio run -e fnk0104`.
- Filesystem image: `pio run -e fnk0104 -t buildfs`.
- Web installer packages are generated by `python tools/build_release.py fnk0104`; firmware image names use English terms (`bootloader`, `partitions`, `firmware`, `filesystem`).
- PC simulator environment: `pio run -e pc` (run the configured simulator target where supported).
- The test workflow must build only test artifacts and must never publish or overwrite the stable `firmware-ru` release.
- Verify HTML links, locale selection, persisted language migration, Python syntax and both firmware targets where available.

## Repository layout

```
radio-mundial/
├── CLAUDE.md
├── platformio.ini
├── partitions_16mb.csv
├── src/          shared firmware and hardware abstraction layers
├── include/      configuration and project metadata
├── data/         generated station and map data
├── tools/        Python generators and build scripts
├── docs/         web installer, manuals and test pages
├── enclosure/      3D-printable enclosures
└── dac-kit/      optional external-DAC wiring kit
```


## Naming and compatibility

- Source filenames, build scripts, documentation paths and new identifiers use English names.
- Keep the on-device filesystem paths `emisoras/`, `regiones/`, `mapas/` and `paises.txt` unchanged until a versioned migration updates the firmware, SD-card layout, generated packages and update protocol together.
- Keep the published `/emisoras/` update endpoint stable for existing radios. A repository folder rename must not silently break over-the-air station updates.

## Known constraints

- The 2.8-inch touchscreen requires large, finger-friendly targets; do not assume mouse-like precision or free zoom.
- Not every stream that works in VLC will work on the ESP32. Filter and test station URLs using the board's actual playback constraints.
- ESP32-S3 does not support Bluetooth Classic A2DP audio output.
- Station URLs can change. The database generator must remain reproducible, and the station list can be updated from the settings UI.

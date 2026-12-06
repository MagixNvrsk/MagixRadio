# Radio Mundial

**English** · [Русский](README.ru.md)

Desktop internet radio with a **touch world map**: tap a region, pick a country, a station… and it plays. Built for the maker community: a cheap board, no servers of its own, no API keys, and easy to install. Interface in English and Russian.

> **Status: works on the Freenove FNK0104.** The manual and the 3D case guide are still in progress.

## Install

**👉 https://magixnvrsk.github.io/MagixRadio/install/**

**📖 Manual:** https://magixnvrsk.github.io/MagixRadio/manual/

**🎞️ Media converter:** https://magixnvrsk.github.io/MagixRadio/media-converter-local/

**🖨️ 3D case:** [MakerWorld](https://makerworld.com/en/models/3568249) · [Printables](https://www.printables.com/model/1905906) (files also in [`enclosure/compact`](enclosure/compact))

**🛠️ Step-by-step build guide:** [Instructables](https://www.instructables.com/Radio-Mundial-a-Tiny-Cute-Internet-Radio-With-a-To/) · **🎬 Video:** [YouTube](https://youtu.be/h7qwVlGDZos)

From Chrome or Edge on a computer: plug the board in over USB, click "Install" and, when it finishes, connect the radio to your Wi-Fi from the same page (or later, from your phone, with the QR code shown on the screen). To publish a new version: `python tools/build_release.py`.

## Choose your build

The firmware is the same for both: install it once and it adapts to what you connect.

| | **Basic** | **Backpack** (optional) |
|---|---|---|
| What you need | Only the Freenove kit (and the printed case) | The basic build plus a PCM5102A DAC, 2 × 18650 cells in parallel, a small switch and a deeper back cover |
| Sound | Built-in speaker | Built-in speaker or line out (3.5 mm jack) to an amplifier, powered speakers or headphones |
| Power | USB-C | USB-C or battery, with a switch |
| Guide | [Manual](https://magixnvrsk.github.io/MagixRadio/manual/) | [Backpack build](https://magixnvrsk.github.io/MagixRadio/manual/backpack.html) · files in [`enclosure/dac`](enclosure/dac) and [`dac-kit`](dac-kit) |

## Where to buy

**Freenove FNK0104, «2.8 Inch IPS Touch» version** (the radio does not work on the version without touch):
[Amazon US](https://link.amazon/A0fZ7EvDX) · [Amazon Spain](https://link.amazon/B0c9qnA3x)

**PCM5102A DAC board** (only for the optional backpack build):
[Amazon US](https://link.amazon/B0ffhmyiR) · [Amazon Spain](https://link.amazon/B0gVLuIq0)

<sub>Affiliate links: as an Amazon Associate I earn from qualifying purchases, at no extra cost to you.</sub>

## Features

- World map and 9 regions with large touch zones (made for fingers).
- About **3,700 tested stations** from 207 countries, tested the way the board requests them.
- **Search** with an on-screen keyboard and **13 genres** (pop, rock, news, jazz, classical…).
- **My stations**: add up to 20 stations of your own from the install page, over USB.
- **Battery level**: if you fit a battery, an icon shows when it is getting low (no icon when it is full or there is no battery), and a grey battery with an ✕ when its switch is off.
- **External DAC output** (optional): line out through a PCM5102A board, chosen in Settings.
- **Wi-Fi icon** when the signal is weak or lost, and the signal strength in Settings.
- A stopped radio **stays silent** after a restart; unexpected restarts and Wi-Fi drops are shown in Settings.
- **Favorites**, **recent stations**, **random station from anywhere in the world** and the title of the song playing.
- **Local time** of the station's country (the capital or main city in countries with several time zones).
- **Alarms** that wake the radio from sleep: a station or a built-in tone, 10-minute snooze and an LED sunrise. **Sleep timer** too.
- Stations that keep failing move to the end of the list, and come back when they play again.
- **Update the stations from Settings**, without flashing.
- Remembers the last station and the volume; sleep screen with a clock, the weather and air quality.
- English or Russian: chosen on first boot.

## Boards

| Board | Status |
|---|---|
| **Freenove FNK0104** (ESP32-S3, 2.8" capacitive touch, ES8311 audio) | Works: screen, touch, sound, LED, sleep, alarms and web installer |
| **PC simulator** (Windows, LVGL + SDL2) | Complete |

## Layout

```
src/          firmware (shared LVGL interface + one HAL layer per board)
include/      configuration (lv_conf.h, HAL, branding)
data/         maps, stations and search index (uploaded to the board)
tools/        Python scripts that build the data and the published firmware
docs/         install page (GitHub Pages) and documentation
```

The source code comments are in Spanish.

## PC simulator

Requirements: PlatformIO, MSYS2 with gcc and SDL2, and FFmpeg (`ffplay`) for sound.

```
pio run -e pc -t exec
```

## Rebuilding the data

```
python -m pip install -r tools/requirements.txt
python tools/build_maps.py
python tools/build_zonas.py
python tools/build_stations.py --descargar --probar
python tools/build_paquete.py
```

`build_paquete.py` writes `docs/emisoras/`, the package radios download from Settings. Publishing it to `main` updates every radio that asks for it.

## Licenses

- **Code** (firmware, tools, install page): **GPL-3.0** — see [`LICENSE`](LICENSE).
- **Content** (manuals, 3D case, logo, images): **CC BY-NC-SA 4.0** — see [`LICENSE-CONTENIDO.md`](LICENSE-CONTENIDO.md).

## Credits

**Contributors**
- Jay ([@jsissom](https://github.com/jsissom)): battery level, external DAC fixes and macOS build.

**Data**
- Maps: [Natural Earth](https://www.naturalearthdata.com/) (public domain).
- Stations: [radio-browser.info](https://www.radio-browser.info/), a free community database.
- Weather and air quality: [Open-Meteo.com](https://open-meteo.com/) (CC BY 4.0). Location from the internet connection: [ip-api.com](https://ip-api.com/), or a city chosen in Settings with the [Open-Meteo geocoding API](https://open-meteo.com/en/docs/geocoding-api). Both free for non-commercial use, without keys.

**Fonts**
- [Montserrat](https://github.com/JulietaUla/Montserrat) — SIL Open Font License 1.1.
- [Font Awesome Free](https://fontawesome.com/) 5 symbols (via LVGL) — fonts SIL OFL 1.1, icons CC BY 4.0.

**Firmware libraries**
- [LVGL](https://lvgl.io/) — MIT.
- [LovyanGFX](https://github.com/lovyan03/LovyanGFX) — FreeBSD.
- [ArduinoJson](https://arduinojson.org/) — MIT.
- [ESP32-audioI2S](https://github.com/schreibfaul1/ESP32-audioI2S) — GPL-3.0.
- [WiFiManager](https://github.com/tzapu/WiFiManager) — MIT.
- [Improv SDK](https://github.com/improv-wifi/sdk-cpp) — Apache-2.0.

**Web installer**
- [ESP Web Tools](https://esphome.github.io/esp-web-tools/) — Apache-2.0.

**Tools**
- [Shapely](https://github.com/shapely/shapely) (BSD), [Pillow](https://python-pillow.org/) (HPND), [NumPy](https://numpy.org/) (BSD), [anyascii](https://github.com/anyascii/anyascii) (ISC), [lv_font_conv](https://github.com/lvgl/lv_font_conv) (MIT), [SDL2](https://www.libsdl.org/) (zlib), [esptool](https://github.com/espressif/esptool) (GPL-2.0).

Inspired by the idea of exploring the world's radio on a map; name, design and code are original.

---

A project by **@Adriancubas1980** · [YouTube](https://www.youtube.com/@Adriancubas1980)

# Radio Mundial

[English](README.md) · **Русский**

Настольное интернет-радио с **сенсорной картой мира**: нажимаешь регион, выбираешь страну, станцию… и она играет. Проект для мейкеров: недорогая плата, без собственных серверов и API-ключей, легко устанавливается. Интерфейс на английском и русском языках.

> **Статус: работает на Freenove FNK0104.** Руководство и инструкция по корпусу 3D ещё дорабатываются.

## Установка

**👉 https://magixnvrsk.github.io/radio-mundial/install/** — веб-установщик с русской прошивкой

**📖 Руководство:** https://magixnvrsk.github.io/radio-mundial/manual/ (на английском) · [русское руководство](https://magixnvrsk.github.io/radio-mundial/manual/ru/) · [на русском](https://magixnvrsk.github.io/radio-mundial/manual/ru/)

**🖨️ Корпус 3D:** [MakerWorld](https://makerworld.com/es/models/3568249) · [Printables](https://www.printables.com/model/1905906) (файлы также в [`carcasa/pequena`](carcasa/pequena))

**🛠️ Пошаговая инструкция по сборке (на английском):** [Instructables](https://www.instructables.com/Radio-Mundial-a-Tiny-Cute-Internet-Radio-With-a-To/) · **🎬 Видео:** [YouTube](https://youtu.be/h7qwVlGDZos)

### Прошивка из браузера (рекомендуется)

1. Откройте страницу установки в **Chrome или Edge** на компьютере: браузерная прошивка использует Web Serial API, в Firefox и на телефоне она не работает.
2. Подключите плату к компьютереру кабелем **USB** (нужен кабель с передачей данных, не только зарядный).
3. Нажмите «Connect», выберите появившийся COM-порт (например `COM3` / `USB Serial`) и подтвердите установку прошивки для FNK0104.
4. Дальше два варианта:
   - радио уже работало и в нём сохранён Wi-Fi — просто **Install**: прошивка заменится, а настройки сохранятся;
   - плата не загружается или ведёт себя странно — сначала **Erase device memory**, затем ещё раз **Install**: Wi-Fi и язык придётся настроить заново.
5. После прошивки радио перезапустится само; при первом включении выберите язык **«Русский»** и настройте Wi-Fi по QR-коду на экране.

### Прошивка по USB через esptool (альтернатива)

Скачайте [релиз firmware-ru](https://github.com/MagixNvrsk/radio-mundial/releases/tag/firmware-ru) — в нём 5 частей прошивки, `manifest-fnk0104.json` для веб-установщика и полный образ:

```
python -m esptool --chip esp32s3 --port COM_ПОРТ --baud 921600 --before default_reset --after hard_reset write_flash ^
  0x0 radio-mundial-fnk0104-arranque.bin ^
  0x8000 radio-mundial-fnk0104-particiones.bin ^
  0xe000 radio-mundial-fnk0104-otadata.bin ^
  0x10000 radio-mundial-fnk0104-programa.bin ^
  0x310000 radio-mundial-fnk0104-datos.bin
```

Пятью частями прошиваются только нужные разделы — сохранённый Wi-Fi не пострадает. Полный образ `radio-mundial-fnk0104-completo.bin` (одна команда: `write_flash 0x0 …completo.bin`) перезаписывает и раздел nvs нулями — настройки Wi-Fi и язык придётся задать заново.

Чтобы выпустить новую версию: `python tools/build_release.py` — либо просто запушьте изменения в ветку `ruso`: GitHub Actions соберёт прошивку сами и обновят релиз `firmware-ru`.

## Выберите комплектацию

Прошивка одна и та же для обоих вариантов: устанавливается один раз и подстраивается под подключённое железо.

| | **Базовая** | **С «рюкзаком»** (опционально) |
|---|---|---|
| Что нужно | Только комплект Freenove (и напечатанный корпус) | Базовая плюс DAC PCM5102A, 2 банки 18650 параллельно, маленький выключатель и более глубокая задняя крышка |
| Звук | Встроенный динамик | Встроенный динамик или линейный выход (джек 3,5 мм) на усилитель, активные колонки или наушники |
| Питание | USB-C | USB-C или аккумулятор с выключателем |
| Инструкция | [Руководство](https://adriancubasalvarez.github.io/radio-mundial/manual/es/) | [Сборка с «рюкзаком»](https://magixnvrsk.github.io/radio-mundial/manual/ru/backpack.html) · файлы в [`carcasa/dac`](carcasa/dac) и [`kit_dac`](kit_dac) |

## Где купить

**Freenove FNK0104, версия «2.8 Inch IPS Touch»** (радио не работает на версии без сенсора):
[Amazon Испания](https://link.amazon/B0c9qnA3x) · [Amazon США](https://link.amazon/A0fZ7EvDX)

**Плата DAC PCM5102A** (только для опциональной сборки с «рюкзаком»):
[Amazon Испания](https://link.amazon/B0gVLuIq0) · [Amazon США](https://link.amazon/B0ffhmyiR)

<sub>Партнёрские ссылки: как участник Amazon Associates я получаю доход с покупок, отвечающих требованиям программы, без доплаты для вас.</sub>

## Что умеет

- Карта мира и 9 регионов с большими сенсорными зонами (рассчитаны на палец).
- Около **3 700 проверенных станций** из 207 стран, протестированных так, как это нужно плате.
- **Поиск** с экранной клавиатурой и **13 жанров** (поп, рок, новости, джаз, классика…).
- **Мои станции**: до 20 собственных станций со страницы установки, по USB.
- **Уровень батареи**: если вставить аккумулятор, значок предупреждает о разрядке (без значка, если полная или батареи нет), а серая батарейка с ✕ показывает, что её выключатель выключен.
- **Выход на внешний DAC** (опционально): линейный выход через плату PCM5102A, выбирается в Настройках.
- **Значок Wi-Fi** при слабом сигнале или обрыве, а уровень сигнала — в Настройках.
- Если радио было остановлено, после перезапуска оно **не включается само**; неожиданные перезагрузки и обрывы Wi-Fi видны в Настройках.
- **Избранное**, **недавние**, **случайная станция мира** и название играющей песни.
- **Местное время** страны станции (время столицы или главного города в странах с несколькими зонами).
- **Будильники** будят радио: станция или собственный тон, отложить на 10 минут и «рассвет» с LED. Есть и **таймер сна**.
- Станции, которые часто не отвечают, опускаются в конец списка и возвращаются, когда снова играют.
- **Обновляйте список станций из Настроек**, без перепрошивки.
- Помнит последнюю станцию и громкость; экран ожидания с часами, погодой и качеством воздуха.
- На английском или русском: выбирается при первом включении.

## Платы

| Плата | Статус |
|---|---|
| **Freenove FNK0104** (ESP32-S3, 2,8" ёмкостный сенсор, аудио ES8311) | Работает: экран, сенсор, звук, LED, ожидание, будильники и веб-установщик |
| **Симулятор на ПК** (Windows, LVGL + SDL2) | Полный |

## Структура

```
src/          прошивка (общий интерфейс LVGL + слой HAL по платам)
include/      конфигурация (lv_conf.h, HAL, бренд)
data/         карты, станции и индекс поиска (загружаются на плату)
tools/        скрипты на Python, генерирующие данные и опубликованную прошивку
docs/         страница установки (GitHub Pages) и документация
```

## Симулятор на ПК

Требования: PlatformIO, MSYS2 с gcc и SDL2, а также FFmpeg (`ffplay`) для звука.

```
pio run -e pc -t exec
```

## Перегенерация данных

```
python -m pip install -r tools/requirements.txt
python tools/build_maps.py
python tools/build_zonas.py
python tools/build_stations.py --descargar --probar
python tools/build_paquete.py
```

`build_paquete.py` пишет `docs/emisoras/` — пакет, который радио скачивают из Настроек. После публикации в `main` он приходит всем радио, которые запрашивают обновление.

## Лицензии

- **Код** (прошивка, инструменты, страница установки): **GPL-3.0** — см. [`LICENSE`](LICENSE).
- **Контент** (руководства, корпус 3D, логотип, изображения): **CC BY-NC-SA 4.0** — см. [`LICENSE-CONTENIDO.md`](LICENSE-CONTENIDO.md).

## Благодарности

**Участники**
- Jay ([@jsissom](https://github.com/jsissom)): уровень батареи, исправления внешнего DAC и сборка на macOS.

**Данные**
- Карты: [Natural Earth](https://www.naturalearthdata.com/) (public domain).
- Станции: [radio-browser.info](https://www.radio-browser.info/), общественная бесплатная база.
- Погода и качество воздуха: [Open-Meteo.com](https://open-meteo.com/) (CC BY 4.0). Определение места по интернет-подключению: [ip-api.com](https://ip-api.com/), либо город, выбранный в Настройках, через [геокодер Open-Meteo](https://open-meteo.com/en/docs/geocoding-api). Оба бесплатны для некоммерческого использования и без ключей.

**Шрифты**
- [Montserrat](https://github.com/JulietaUla/Montserrat) — SIL Open Font License 1.1.
- Символы [Font Awesome Free](https://fontawesome.com/) 5 (через LVGL) — шрифты SIL OFL 1.1, иконки CC BY 4.0.

**Библиотеки прошивки**
- [LVGL](https://lvgl.io/) — MIT.
- [LovyanGFX](https://github.com/lovyan03/LovyanGFX) — FreeBSD.
- [ArduinoJson](https://arduinojson.org/) — MIT.
- [ESP32-audioI2S](https://github.com/schreibfaul1/ESP32-audioI2S) — GPL-3.0.
- [WiFiManager](https://github.com/tzapu/WiFiManager) — MIT.
- [Improv SDK](https://github.com/improv-wifi/sdk-cpp) — Apache-2.0.

**Веб-установщик**
- [ESP Web Tools](https://esphome.github.io/esp-web-tools/) — Apache-2.0.

**Инструменты**
- [Shapely](https://github.com/shapely/shapely) (BSD), [Pillow](https://python-pillow.org/) (HPND), [NumPy](https://numpy.org/) (BSD), [anyascii](https://github.com/anyascii/anyascii) (ISC), [lv_font_conv](https://github.com/lvgl/lv_font_conv) (MIT), [SDL2](https://www.libsdl.org/) (zlib), [esptool](https://github.com/espressif/esptool) (GPL-2.0).

Вдохновлено идеей исследовать радио мира через карту; имя, дизайн и код — собственные.

---

Проект **@Adriancubas1980** · [YouTube](https://www.youtube.com/@Adriancubas1980)

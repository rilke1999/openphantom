# Releases

Built programs for the [workbench](../../docs/WORKBENCH.md), made by `make.sh`. `manifest.json` names them with their SHA-256; `at` is the address in the chip.
Source: this repository, at the commit that added the version.

The programs contain these libraries, unchanged; versions as in [platformio.ini](../platformio.ini):

| Library | Licence |
|---|---|
| [ESP Async WebServer](https://github.com/ESP32Async/ESPAsyncWebServer), [Async TCP](https://github.com/ESP32Async/AsyncTCP) | LGPL-3.0 |
| [Arduino core for the ESP32](https://github.com/espressif/arduino-esp32) | LGPL-2.1 |
| [ESP-IDF](https://github.com/espressif/esp-idf), [NimBLE-Arduino](https://github.com/h2zero/NimBLE-Arduino) | Apache-2.0 |
| [TMCStepper](https://github.com/teemuatlut/TMCStepper), [ArduinoJson](https://github.com/bblanchon/ArduinoJson) | MIT |

To use another version of an LGPL library, change it in `platformio.ini` and build again.

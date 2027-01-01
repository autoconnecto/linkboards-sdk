# LinkBoards MicroPython SDK

Single-file MicroPython SDK for ESP32, ESP8266, and Raspberry Pi Pico W.

## Setup on Board
1. Ensure `umqtt.simple` is available on the board (most ESP32/Pico W builds include it, or run `import mip; mip.install("umqtt.simple")` over Wi-Fi).
2. Upload `linkboards_mp.py` and `main.py` to your board using Thonny or `mpremote`.
3. Set `WIFI_SSID`, `WIFI_PASS`, and `DEVICE_TOKEN` in `main.py` and reset the board.

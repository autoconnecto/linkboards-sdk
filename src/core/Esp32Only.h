#pragma once

// Full ESP32 native transport (MQTTS + WSS + ESP32 dual-slot OTA + ESP32 PPP)
// compiles on ESP32 / S2 / S3 / C3 / C6; all other Arduino architectures
// (ESP8266, RP2040/RP2350 Pico W, STM32, Uno R4 WiFi, SAMD, Teensy, Ethernet,
// Cellular TinyGSM) automatically use src/portable/LinkBoardsPortableSDK.h.
#if defined(ESP32) || defined(ARDUINO_ARCH_ESP32)
#define AUTOCONNECTO_ESP32_CLIENT 1
#endif

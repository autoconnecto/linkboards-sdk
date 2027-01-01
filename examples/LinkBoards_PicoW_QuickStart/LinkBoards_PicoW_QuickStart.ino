// =========================================================================
// LinkBoards_PicoW_QuickStart — Raspberry Pi Pico W / Pico 2 W (RP2040/RP2350)
// Core: Raspberry Pi Pico/RP2040 by Earle Philhower (Board: Raspberry Pi Pico W)
// Connects over MQTTS TLS (:8883) using the unified <LinkBoardsSDK.h> API.
// =========================================================================

#include <LinkBoardsSDK.h>

#define WIFI_SSID     "YOUR_WIFI_SSID"
#define WIFI_PASSWORD "YOUR_WIFI_PASSWORD"
#define DEVICE_TOKEN  "YOUR_LINKBOARDS_DEVICE_TOKEN"

#ifndef LED_BUILTIN
#define LED_BUILTIN 25
#endif

LinkBoardsSDK sdk;
static unsigned long lastPubMs = 0;
static int currentPwm = 50;

void onAttrNum(const String& key, float value) {
  if (key == "ch1") {
    bool on = value >= 0.5f;
    digitalWrite(LED_BUILTIN, on ? HIGH : LOW);
    sdk.sendClientAttribute("ch1", on ? 1.0f : 0.0f);
  } else if (key == "pwm") {
    currentPwm = constrain((int)(value + 0.5f), 0, 100);
    sdk.sendClientAttribute("pwm", (float)currentPwm);
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(LED_BUILTIN, OUTPUT);
  digitalWrite(LED_BUILTIN, LOW);

  SDKConfig cfg;
  cfg.wifiSSID     = WIFI_SSID;
  cfg.wifiPassword = WIFI_PASSWORD;
  cfg.mqttHost     = "mqtt.linkboards.in";
  cfg.mqttPort     = 8883;
  cfg.mqttUseTls   = true;
  cfg.deviceToken  = DEVICE_TOKEN;

  sdk.onAttributeUpdate(onAttrNum);
  sdk.onConnect([](bool connected) {
    if (connected) sdk.requestSharedAttributes();
  });
  sdk.begin(cfg);
  Serial.println("[LinkBoards] Raspberry Pi Pico W QuickStart booted");
}

void loop() {
  sdk.loop();

  unsigned long now = millis();
  if (lastPubMs == 0 || now - lastPubMs >= 6000UL) {
    lastPubMs = now;
    sdk.sendTelemetry("temperature", 26.9f, "voltage", 3.31f, "pwm", (float)currentPwm);
  }
}

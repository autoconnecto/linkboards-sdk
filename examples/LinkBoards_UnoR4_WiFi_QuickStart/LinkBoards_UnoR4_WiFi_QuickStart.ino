// =========================================================================
// LinkBoards_UnoR4_WiFi_QuickStart — Arduino Uno R4 WiFi on LinkBoards
// Connects over TLS (:8883) via Uno R4's built-in WiFiS3 radio using the
// unified <LinkBoardsSDK.h> C++ API.
// =========================================================================

#include <LinkBoardsSDK.h>

#define WIFI_SSID     "YOUR_WIFI_SSID"
#define WIFI_PASSWORD "YOUR_WIFI_PASSWORD"
#define DEVICE_TOKEN  "YOUR_LINKBOARDS_DEVICE_TOKEN"

#ifndef LED_BUILTIN
#define LED_BUILTIN 13
#endif

LinkBoardsSDK sdk;
static unsigned long lastPubMs = 0;

void onAttrNum(const String& key, float value) {
  if (key == "ch1") {
    bool on = value >= 0.5f;
    digitalWrite(LED_BUILTIN, on ? HIGH : LOW);
    sdk.sendClientAttribute("ch1", on ? 1.0f : 0.0f);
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
}

void loop() {
  sdk.loop();

  unsigned long now = millis();
  if (lastPubMs == 0 || now - lastPubMs >= 6000UL) {
    lastPubMs = now;
    sdk.sendTelemetry("temperature", 26.5f, "humidity", 52.0f);
  }
}

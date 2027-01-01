// =========================================================================
// LinkBoards_ESP8266_QuickStart — NodeMCU / Wemos D1 Mini on LinkBoards
// Uses the exact same 14-line <LinkBoardsSDK.h> C++ API over BearSSL MQTTS
// (mqtt.linkboards.in:8883) with real-time telemetry, ch1 relay, pwm dimmer,
// and automatic cold-boot shared-attribute restore.
// =========================================================================

#include <LinkBoardsSDK.h>

#define WIFI_SSID     "YOUR_WIFI_SSID"
#define WIFI_PASSWORD "YOUR_WIFI_PASSWORD"
#define DEVICE_TOKEN  "YOUR_LINKBOARDS_DEVICE_TOKEN"

#define RELAY_PIN 2  // Built-in LED on NodeMCU / D1 Mini (GPIO 2)

LinkBoardsSDK sdk;
static unsigned long lastPubMs = 0;
static int currentPwm = 65;

void onAttrNum(const String& key, float value) {
  if (key == "ch1") {
    bool on = value >= 0.5f;
    digitalWrite(RELAY_PIN, on ? LOW : HIGH);  // ESP8266 built-in LED is active-LOW
    sdk.sendClientAttribute("ch1", on ? 1.0f : 0.0f);
  } else if (key == "pwm") {
    currentPwm = constrain((int)(value + 0.5f), 0, 100);
    sdk.sendClientAttribute("pwm", (float)currentPwm);
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, HIGH);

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
  Serial.println("[LinkBoards] ESP8266 QuickStart booted");
}

void loop() {
  sdk.loop();

  unsigned long now = millis();
  if (lastPubMs == 0 || now - lastPubMs >= 6000UL) {
    lastPubMs = now;
    StaticJsonDocument<192> doc;
    doc["temperature"] = 27.4f;
    doc["humidity"]    = 56.0f;
    doc["pwm"]         = currentPwm;
    sdk.sendTelemetry(doc);
  }
}

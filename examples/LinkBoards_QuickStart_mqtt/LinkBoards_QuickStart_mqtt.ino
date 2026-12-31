// =========================================================================
// LinkBoards_QuickStart_mqtt — ESP32 QuickStart for LinkBoards (linkboards.in)
// Publishes simulated telemetry (temperature, voltage, pwm) every 5s and
// responds to ch1 (Switch) and pwm (Slider) controls from the LinkBoards app.
// =========================================================================

#include <AutoconnectoSDK.h>

#define WIFI_SSID     "YOUR_WIFI_SSID"
#define WIFI_PASSWORD "YOUR_WIFI_PASSWORD"
#define DEVICE_TOKEN  "YOUR_LINKBOARDS_DEVICE_TOKEN"

#define RELAY_PIN 2  // Built-in LED / Relay on most ESP32 dev boards

AutoconnectoSDK sdk;
static unsigned long lastPubMs = 0;
static int currentPwm = 65;

void onAttrNum(const String& key, float value) {
  Serial.printf("[LinkBoards] Num %s = %.2f\n", key.c_str(), value);
  if (key == "ch1") {
    digitalWrite(RELAY_PIN, value >= 0.5f ? HIGH : LOW);
  } else if (key == "pwm") {
    currentPwm = constrain((int)roundf(value), 0, 100);
  }
}

void onAttrStr(const String& key, const String& value) {
  Serial.printf("[LinkBoards] Str %s = %s\n", key.c_str(), value.c_str());
  if (key == "ch1") {
    bool on = (value == "true" || value == "1" || value == "ON" || value == "on");
    digitalWrite(RELAY_PIN, on ? HIGH : LOW);
  } else if (key == "pwm") {
    currentPwm = constrain(value.toInt(), 0, 100);
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, LOW);

  SDKConfig config;
  config.wifiSSID     = WIFI_SSID;
  config.wifiPassword = WIFI_PASSWORD;

  // Production TLS MQTT endpoint
  config.mqttHost = "mqtt.linkboards.in";
  config.mqttPort = 8883;
  config.enableMQTT = true;
  config.enableWS = false;
  config.allowInsecureTLS = false;
  config.deviceToken = DEVICE_TOKEN;
  config.enableSerialLogs = true;

  sdk.onAttributeUpdate(onAttrNum);
  sdk.onAttributeStringUpdate(onAttrStr);
  sdk.begin(config);
  Serial.println("[LinkBoards] QuickStart node booted");
}

void loop() {
  sdk.loop();

  unsigned long now = millis();
  if (lastPubMs == 0 || now - lastPubMs >= 5000UL) {
    lastPubMs = now;
    float temp = 27.5f + 1.5f * sinf((float)now / 15000.0f);
    float volt = 230.0f + 2.0f * cosf((float)now / 20000.0f);

    StaticJsonDocument<256> doc;
    doc["temperature"] = roundf(temp * 10.0f) / 10.0f;
    doc["voltage"]     = roundf(volt * 10.0f) / 10.0f;
    doc["pwm"]         = currentPwm;
    sdk.sendTelemetry(doc);
  }
}

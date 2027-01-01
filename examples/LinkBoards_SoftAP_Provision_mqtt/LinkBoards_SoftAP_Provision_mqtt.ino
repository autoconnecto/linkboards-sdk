// =========================================================================
// LinkBoards_SoftAP_Provision_mqtt — Wi-Fi SoftAP Provisioning for LinkBoards
// Works on ESP32 when BLE is unavailable or on non-BLE mobile devices.
// On first boot (or holding BOOT GPIO 0 for 3s), starts AP:
//   SSID: LinkBoards-Setup-<MAC_SUFFIX>  |  IP: 192.168.4.1
//   POST http://192.168.4.1/provision  JSON: {"ssid":"...","pass":"...","token":"...","host":"mqtt.linkboards.in","port":8883}
// =========================================================================

#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <LinkBoardsSDK.h>

#define BOOT_BTN_PIN 0
#define RELAY_PIN 2

Preferences prefs;
WebServer server(80);
LinkBoardsSDK sdk;

bool provisioned = false;
unsigned long lastPubMs = 0;

void sendCorsHeaders() {
  server.sendHeader("Access-Control-Allow-Origin", "*");
  server.sendHeader("Access-Control-Allow-Methods", "GET, POST, OPTIONS");
  server.sendHeader("Access-Control-Allow-Headers", "Content-Type");
}

void handleProvisionPost() {
  sendCorsHeaders();
  if (!server.hasArg("plain")) {
    server.send(400, "application/json", "{\"error\":\"Missing JSON body\"}");
    return;
  }
  StaticJsonDocument<512> doc;
  DeserializationError err = deserializeJson(doc, server.arg("plain"));
  if (err) {
    server.send(400, "application/json", "{\"error\":\"Invalid JSON\"}");
    return;
  }
  const char* ssid = doc["ssid"] | "";
  const char* pass = doc["pass"] | "";
  const char* token = doc["token"] | "";
  const char* host = doc["host"] | "mqtt.linkboards.in";
  int port = doc["port"] | 8883;

  if (strlen(ssid) == 0 || strlen(token) == 0) {
    server.send(400, "application/json", "{\"error\":\"ssid and token required\"}");
    return;
  }

  prefs.begin("lb_prov", false);
  prefs.putString("ssid", ssid);
  prefs.putString("pass", pass);
  prefs.putString("token", token);
  prefs.putString("host", host);
  prefs.putInt("port", port);
  prefs.end();

  server.send(200, "application/json", "{\"ok\":true,\"rebooting\":true}");
  delay(600);
  ESP.restart();
}

void startSoftAp() {
  uint64_t mac = ESP.getEfuseMac();
  char apName[32];
  snprintf(apName, sizeof(apName), "LinkBoards-Setup-%04X", (uint16_t)(mac & 0xFFFF));

  WiFi.mode(WIFI_AP);
  WiFi.softAP(apName);
  Serial.printf("[LinkBoards SoftAP] Started AP: %s IP: %s\n", apName, WiFi.softAPIP().toString().c_str());

  server.on("/provision", HTTP_OPTIONS, []() {
    sendCorsHeaders();
    server.send(204);
  });
  server.on("/provision", HTTP_POST, handleProvisionPost);
  server.on("/health", HTTP_GET, []() {
    sendCorsHeaders();
    server.send(200, "application/json", "{\"ok\":true}");
  });
  server.begin();
}

void onAttrNum(const String& key, float value) {
  if (key == "ch1") {
    bool on = value >= 0.5f;
    digitalWrite(RELAY_PIN, on ? HIGH : LOW);
    sdk.sendClientAttribute("ch1", on ? 1.0f : 0.0f);
  }
}

void onAttrStr(const String& key, const String& value) {
  if (key == "ch1") {
    bool on = (value == "true" || value == "1" || value == "ON" || value == "on");
    digitalWrite(RELAY_PIN, on ? HIGH : LOW);
    sdk.sendClientAttribute("ch1", on ? 1.0f : 0.0f);
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, LOW);

  prefs.begin("lb_prov", true);
  String ssid = prefs.getString("ssid", "");
  String pass = prefs.getString("pass", "");
  String token = prefs.getString("token", "");
  String host = prefs.getString("host", "mqtt.linkboards.in");
  int port = prefs.getInt("port", 8883);
  prefs.end();

  if (ssid.length() == 0 || token.length() == 0) {
    startSoftAp();
    return;
  }

  provisioned = true;
  SDKConfig cfg;
  cfg.wifiSSID         = ssid;
  cfg.wifiPassword     = pass;
  cfg.deviceToken      = token;
  cfg.mqttHost         = host;
  cfg.mqttPort         = (uint16_t)port;
  cfg.enableMQTT       = true;
  cfg.enableWS         = false;
  cfg.mqttUseTls       = (port == 8883);
  cfg.allowInsecureTLS = false;
  cfg.enableSerialLogs = true;

  sdk.onAttributeUpdate(onAttrNum);
  sdk.onAttributeStringUpdate(onAttrStr);
  sdk.onConnect([](bool connected) {
    if (connected) sdk.requestSharedAttributes();
  });
  sdk.begin(cfg);
  Serial.println("[LinkBoards SoftAP] Provisioned node booted");
}

void loop() {
  if (digitalRead(BOOT_BTN_PIN) == LOW) {
    unsigned long start = millis();
    while (digitalRead(BOOT_BTN_PIN) == LOW && millis() - start < 3000) delay(50);
    if (millis() - start >= 3000) {
      prefs.begin("lb_prov", false);
      prefs.clear();
      prefs.end();
      ESP.restart();
    }
  }

  if (!provisioned) {
    server.handleClient();
    return;
  }

  sdk.loop();
  unsigned long now = millis();
  if (lastPubMs == 0 || now - lastPubMs >= 6000UL) {
    lastPubMs = now;
    StaticJsonDocument<128> doc;
    doc["temperature"] = 27.5f;
    sdk.sendTelemetry(doc);
  }
}

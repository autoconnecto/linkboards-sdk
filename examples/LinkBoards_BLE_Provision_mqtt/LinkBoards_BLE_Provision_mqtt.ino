/*
  LinkBoards BLE Wi-Fi Provisioning + MQTT Example (ESP32)

  Flow:
  1. On first boot (or when BOOT button GPIO0 is held for 3s), the ESP32 starts
     advertising over BLE as "LinkBoards-<MAC>" with:
       Service UUID:        4fafc201-1fb5-459e-8fcc-c5c9c331914b
       Characteristic UUID: beb5483e-36e1-4688-b7f5-ea07361b26a8
  2. In the LinkBoards mobile app, tap "+ Add Device" -> "BLE Wi-Fi Setup",
     enter Device Name, Wi-Fi SSID, and Wi-Fi Password, then tap
     "Scan & Provision via BLE".
  3. The app writes JSON:
       {"ssid":"...","pass":"...","token":"...","host":"mqtt.linkboards.in","port":1883}
  4. The ESP32 saves credentials in NVS (Preferences) and reboots into normal
     Wi-Fi + MQTT telemetry/control mode.
*/

#include <WiFi.h>
#include <Preferences.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <ArduinoJson.h>
#include <AutoconnectoSDK.h>

#define BLE_SERVICE_UUID "4fafc201-1fb5-459e-8fcc-c5c9c331914b"
#define BLE_CHAR_UUID    "beb5483e-36e1-4688-b7f5-ea07361b26a8"
#define RESET_PIN        0
#define RELAY_PIN        2

Preferences prefs;
String wifiSsid, wifiPass, deviceToken, mqttHost;
int mqttPort = 1883;
bool provisioned = false;

WiFiClient wifiClient;
AutoconnectoClient* lbClient = nullptr;

class ProvisionCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* pChar) override {
    String raw = pChar->getValue().c_str();
    StaticJsonDocument<512> doc;
    if (deserializeJson(doc, raw) != DeserializationError::Ok) {
      Serial.println("[BLE] Invalid JSON payload");
      return;
    }
    const char* ssid = doc["ssid"] | "";
    const char* pass = doc["pass"] | "";
    const char* tok  = doc["token"] | "";
    const char* host = doc["host"] | "mqtt.linkboards.in";
    int port         = doc["port"] | 1883;

    if (strlen(ssid) == 0 || strlen(tok) == 0) {
      Serial.println("[BLE] Missing ssid or token");
      return;
    }

    prefs.begin("linkboards", false);
    prefs.putString("ssid", ssid);
    prefs.putString("pass", pass);
    prefs.putString("token", tok);
    prefs.putString("host", host);
    prefs.putInt("port", port);
    prefs.end();

    Serial.println("[BLE] Saved credentials. Rebooting...");
    delay(400);
    ESP.restart();
  }
};

void startBleProvisioning() {
  uint64_t chipId = ESP.getEfuseMac();
  char advName[32];
  snprintf(advName, sizeof(advName), "LinkBoards-%04X", (uint16_t)(chipId & 0xFFFF));

  BLEDevice::init(advName);
  BLEServer* server = BLEDevice::createServer();
  BLEService* service = server->createService(BLE_SERVICE_UUID);
  BLECharacteristic* ch = service->createCharacteristic(
    BLE_CHAR_UUID,
    BLECharacteristic::PROPERTY_WRITE
  );
  ch->setCallbacks(new ProvisionCallbacks());
  service->start();

  BLEAdvertising* adv = BLEDevice::getAdvertising();
  adv->addServiceUUID(BLE_SERVICE_UUID);
  adv->setScanResponse(true);
  BLEDevice::startAdvertising();

  Serial.print("[BLE] Advertising as ");
  Serial.println(advName);
}

void onSharedAttribute(const char* key, JsonVariant val) {
  if (strcmp(key, "ch1") == 0) {
    bool on = val.as<bool>();
    digitalWrite(RELAY_PIN, on ? HIGH : LOW);
    Serial.printf("[MQTT] ch1 -> %s\n", on ? "ON" : "OFF");
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(RESET_PIN, INPUT_PULLUP);
  pinMode(RELAY_PIN, OUTPUT);

  prefs.begin("linkboards", true);
  wifiSsid    = prefs.getString("ssid", "");
  wifiPass    = prefs.getString("pass", "");
  deviceToken = prefs.getString("token", "");
  mqttHost    = prefs.getString("host", "mqtt.linkboards.in");
  mqttPort    = prefs.getInt("port", 1883);
  prefs.end();

  if (wifiSsid.isEmpty() || deviceToken.isEmpty()) {
    startBleProvisioning();
    return;
  }

  provisioned = true;
  WiFi.begin(wifiSsid.c_str(), wifiPass.c_str());
  Serial.print("[WiFi] Connecting");
  while (WiFi.status() != WL_CONNECTED) {
    delay(400);
    Serial.print(".");
  }
  Serial.println(" connected!");

  lbClient = new AutoconnectoClient(wifiClient, mqttHost.c_str(), mqttPort, deviceToken.c_str());
  lbClient->onSharedAttribute(onSharedAttribute);
  lbClient->connect();
}

unsigned long lastTelemetry = 0;

void loop() {
  if (digitalRead(RESET_PIN) == LOW) {
    delay(3000);
    if (digitalRead(RESET_PIN) == LOW) {
      prefs.begin("linkboards", false);
      prefs.clear();
      prefs.end();
      Serial.println("[SYS] Cleared NVS. Rebooting into BLE mode...");
      ESP.restart();
    }
  }

  if (!provisioned || !lbClient) {
    delay(100);
    return;
  }

  lbClient->loop();

  if (millis() - lastTelemetry > 5000) {
    lastTelemetry = millis();
    StaticJsonDocument<128> doc;
    doc["temperature"] = 27.5 + (random(-15, 16) / 10.0);
    doc["voltage"] = 230.0 + (random(-20, 21) / 10.0);
    lbClient->publishTelemetry(doc);
  }
}

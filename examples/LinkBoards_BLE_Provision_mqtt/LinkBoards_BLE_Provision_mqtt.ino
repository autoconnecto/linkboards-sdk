/*
  LinkBoards BLE Wi-Fi Provisioning + MQTTS + OTA Example (ESP32)

  Flow:
  1. On first boot (or when BOOT button GPIO0 is held for 3s), the ESP32 starts
     advertising over BLE as "LinkBoards-<MAC>" with 517-byte MTU:
       Service UUID:        4fafc201-1fb5-459e-8fcc-c5c9c331914b
       Characteristic UUID: beb5483e-36e1-4688-b7f5-ea07361b26a8
  2. In the LinkBoards mobile app, tap "+ Add Device" -> "BLE",
     enter Device Name, Wi-Fi SSID, and Wi-Fi Password, then tap
     "Scan & Provision via BLE".
  3. The app writes JSON (single packet or chunked):
       {"ssid":"...","pass":"...","token":"...","host":"mqtt.linkboards.in","port":8883}
  4. The ESP32 saves credentials in NVS (Preferences) and reboots into normal
     Wi-Fi + MQTTS telemetry/control mode.
*/

#include <Preferences.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <ArduinoJson.h>
#include <LinkBoardsSDK.h>
#include <OtaUpdate.h>

#define BLE_SERVICE_UUID "4fafc201-1fb5-459e-8fcc-c5c9c331914b"
#define BLE_CHAR_UUID    "beb5483e-36e1-4688-b7f5-ea07361b26a8"
#define RESET_PIN        0
#define RELAY_PIN        2
#define FW_VERSION       "0.4.0"

Preferences prefs;
String wifiSsid, wifiPass, deviceToken, mqttHost;
int mqttPort = 8883;
bool provisioned = false;
int currentPwm = 65;
volatile bool pendingRestart = false;
unsigned long restartAtMs = 0;
static String bleRxBuffer;

LinkBoardsSDK sdk;
AutoconnectoOta ota;
bool otaMarkedValid = false;

class ProvisionCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic* pChar) override {
    String chunk = String(pChar->getValue().c_str());
    if (chunk.isEmpty()) return;
    bleRxBuffer += chunk;
    if (bleRxBuffer.length() > 1024) {
      bleRxBuffer = "";
      return;
    }

    StaticJsonDocument<512> doc;
    if (deserializeJson(doc, bleRxBuffer) != DeserializationError::Ok) {
      // Wait for next BLE chunk if payload exceeded phone MTU
      return;
    }
    bleRxBuffer = "";

    const char* ssid = doc["ssid"] | "";
    const char* pass = doc["pass"] | "";
    const char* tok  = doc["token"] | "";
    const char* host = doc["host"] | "mqtt.linkboards.in";
    int port         = doc["port"] | 8883;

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
    pendingRestart = true;
    restartAtMs = millis() + 600;
  }
};

void startBleProvisioning() {
  uint64_t chipId = ESP.getEfuseMac();
  char advName[32];
  snprintf(advName, sizeof(advName), "LinkBoards-%04X", (uint16_t)(chipId & 0xFFFF));

  BLEDevice::init(advName);
  BLEDevice::setMTU(517);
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

void onAttrNum(const String& key, float value) {
  Serial.printf("[MQTT] Num %s = %.2f\n", key.c_str(), value);
  ota.onSharedAttribute(key, value);
  if (key == "ch1") {
    bool on = value >= 0.5f;
    digitalWrite(RELAY_PIN, on ? HIGH : LOW);
    sdk.sendClientAttribute("ch1", on ? 1.0f : 0.0f);
  } else if (key == "pwm") {
    currentPwm = constrain((int)roundf(value), 0, 100);
    sdk.sendClientAttribute("pwm", (float)currentPwm);
  }
}

void onAttrStr(const String& key, const String& value) {
  Serial.printf("[MQTT] Str %s = %s\n", key.c_str(), value.c_str());
  ota.onSharedAttribute(key, value);
  if (key == "ch1") {
    bool on = (value == "true" || value == "1" || value == "ON" || value == "on");
    digitalWrite(RELAY_PIN, on ? HIGH : LOW);
    sdk.sendClientAttribute("ch1", on ? 1.0f : 0.0f);
  } else if (key == "pwm") {
    currentPwm = constrain(value.toInt(), 0, 100);
    sdk.sendClientAttribute("pwm", (float)currentPwm);
  }
}

void setup() {
  Serial.begin(115200);
  delay(200);
  pinMode(RESET_PIN, INPUT_PULLUP);
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, LOW);

  prefs.begin("linkboards", true);
  wifiSsid    = prefs.getString("ssid", "");
  wifiPass    = prefs.getString("pass", "");
  deviceToken = prefs.getString("token", "");
  mqttHost    = prefs.getString("host", "mqtt.linkboards.in");
  mqttPort    = prefs.getInt("port", 8883);
  prefs.end();

  if (wifiSsid.isEmpty() || deviceToken.isEmpty()) {
    startBleProvisioning();
    return;
  }

  provisioned = true;
  SDKConfig config;
  config.wifiSSID         = wifiSsid;
  config.wifiPassword     = wifiPass;
  config.mqttHost         = mqttHost;
  config.mqttPort         = (uint16_t)mqttPort;
  config.enableMQTT       = true;
  config.enableWS         = false;
  config.mqttUseTls       = (mqttPort == 8883);
  config.allowInsecureTLS = false;
  config.deviceToken      = deviceToken;
  config.enableSerialLogs = true;

  sdk.onAttributeUpdate(onAttrNum);
  sdk.onAttributeStringUpdate(onAttrStr);
  sdk.onConnect([](bool connected) {
    if (connected) sdk.requestSharedAttributes();
  });
  sdk.begin(config);

  OtaConfig otaCfg;
  otaCfg.apiHost = "linkboards.in";
  otaCfg.deviceToken = deviceToken;
  otaCfg.rootCA = AUTOCONNECTO_ROOT_CA;
  otaCfg.allowInsecureTLS = false;
  otaCfg.autoReboot = true;
  ota.begin(otaCfg, [](const char* k, const char* v) -> bool {
    StaticJsonDocument<192> d;
    d[k] = v;
    return sdk.sendClientAttributes(d);
  });
  ota.onProgressReport([](const char* stateKey, const char* state, const char* title, const char* version) -> bool {
    StaticJsonDocument<256> d;
    d[stateKey] = state;
    if (title && title[0]) d["fw_title"] = title;
    if (version && version[0]) d["fw_version"] = version;
    return sdk.sendClientAttributes(d);
  });
  Serial.println("[LinkBoards] Provisioned node booted (fw " FW_VERSION ")");
}

unsigned long lastTelemetry = 0;

void loop() {
  if (pendingRestart && (long)(millis() - restartAtMs) >= 0) {
    ESP.restart();
  }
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

  if (!provisioned) {
    delay(100);
    return;
  }

  sdk.loop();
  ota.loop();
  if (!otaMarkedValid && sdk.connected()) {
    ota.markValidAfterHealthyCheck();
    otaMarkedValid = true;
  }

  unsigned long now = millis();
  if (lastTelemetry == 0 || now - lastTelemetry >= 6000UL) {
    lastTelemetry = now;
    StaticJsonDocument<256> doc;
    doc["temperature"] = roundf((27.5f + 1.5f * sinf((float)now / 15000.0f)) * 10.0f) / 10.0f;
    doc["voltage"]     = roundf((230.0f + 2.0f * cosf((float)now / 20000.0f)) * 10.0f) / 10.0f;
    doc["pwm"]         = currentPwm;
    doc["fw"]          = FW_VERSION;
    sdk.sendTelemetry(doc);
  }
}

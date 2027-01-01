/*
 * LinkBoards Offline BLE Direct Control (No Wi-Fi / No Internet Required)
 *
 * Exposes a BLE GATT service that the LinkBoards Mobile App connects to
 * when operating in "BLE Direct (Offline)" mode.
 * Writes JSON attribute payloads like {"ch1":true} or {"pwm":80} directly
 * to GPIO 2 / hardware outputs.
 */

#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <ArduinoJson.h>

#define SERVICE_UUID        "4fafc201-1fb5-459e-8fcc-c5c9c331914b"
#define CHARACTERISTIC_UUID "beb5483e-36e1-4688-b7f5-ea07361b26a8"
#define RELAY_PIN           2

BLECharacteristic *pCharacteristic = nullptr;
bool deviceConnected = false;

class ServerCallbacks : public BLEServerCallbacks {
  void onConnect(BLEServer* pServer) override {
    deviceConnected = true;
    Serial.println("[BLE] Mobile connected (offline direct mode)");
  }
  void onDisconnect(BLEServer* pServer) override {
    deviceConnected = false;
    Serial.println("[BLE] Mobile disconnected, restarting advertising");
    pServer->startAdvertising();
  }
};

class AttrWriteCallbacks : public BLECharacteristicCallbacks {
  void onWrite(BLECharacteristic *pChar) override {
    String val = String(pChar->getValue().c_str());
    if (val.length() == 0) return;
    Serial.print("[BLE RX] ");
    Serial.println(val);

    StaticJsonDocument<256> doc;
    if (deserializeJson(doc, val) == DeserializationError::Ok) {
      if (!doc["ch1"].isNull()) {
        bool on = doc["ch1"].as<bool>();
        digitalWrite(RELAY_PIN, on ? HIGH : LOW);
        Serial.printf("[GPIO] ch1 -> %s\n", on ? "HIGH" : "LOW");
      }
      if (!doc["pump"].isNull()) {
        bool on = doc["pump"].as<bool>();
        digitalWrite(RELAY_PIN, on ? HIGH : LOW);
        Serial.printf("[GPIO] pump -> %s\n", on ? "HIGH" : "LOW");
      }
      if (!doc["pwm"].isNull()) {
        int pwmVal = constrain(doc["pwm"].as<int>(), 0, 100);
        Serial.printf("[PWM] pwm -> %d%%\n", pwmVal);
      }
    }
  }
};

void setup() {
  Serial.begin(115200);
  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, LOW);

  BLEDevice::init("LinkBoards-BLE-Direct");
  BLEDevice::setMTU(517);
  BLEServer *pServer = BLEDevice::createServer();
  pServer->setCallbacks(new ServerCallbacks());

  BLEService *pService = pServer->createService(SERVICE_UUID);
  pCharacteristic = pService->createCharacteristic(
    CHARACTERISTIC_UUID,
    BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_WRITE
  );
  pCharacteristic->setCallbacks(new AttrWriteCallbacks());
  pCharacteristic->setValue("{\"ch1\":false}");
  pService->start();

  BLEAdvertising *pAdvertising = BLEDevice::getAdvertising();
  pAdvertising->addServiceUUID(SERVICE_UUID);
  pAdvertising->setScanResponse(true);
  BLEDevice::startAdvertising();
  Serial.println("[BLE] LinkBoards Offline Direct Control advertising...");
}

void loop() {
  delay(500);
}

// =========================================================================
// LinkBoards_STM32_Ethernet_mqtt — STM32 (Nucleo / BluePill) + W5500 Ethernet
// Also works on Teensy 4.1, SAMD, or Arduino Mega with W5500 / ENC28J60.
// Injects EthernetClient into <LinkBoardsSDK.h> via sdk.setNetworkClient(...).
// Requires: Arduino Ethernet library (W5100/W5500) + LinkBoardsSDK.
// =========================================================================

#define LINKBOARDS_USE_CUSTOM_CLIENT
#include <SPI.h>
#include <Ethernet.h>
#include <LinkBoardsSDK.h>

#define DEVICE_TOKEN "YOUR_LINKBOARDS_DEVICE_TOKEN"

#ifndef LED_BUILTIN
#define LED_BUILTIN 13
#endif

static byte MAC_ADDR[] = { 0xDE, 0xAD, 0xBE, 0xEF, 0xFE, 0x42 };
EthernetClient ethClient;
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

  Serial.println("[LinkBoards] Initializing W5500 Ethernet via DHCP...");
  Ethernet.begin(MAC_ADDR);
  delay(1000);

  sdk.setNetworkClient(ethClient);

  SDKConfig cfg;
  cfg.mqttHost    = "mqtt.linkboards.in";
  cfg.mqttPort    = 1883;   // Use SSLClient wrapper around ethClient for :8883 TLS
  cfg.mqttUseTls  = false;
  cfg.deviceToken = DEVICE_TOKEN;

  sdk.onAttributeUpdate(onAttrNum);
  sdk.onConnect([](bool connected) {
    if (connected) sdk.requestSharedAttributes();
  });
  sdk.begin(cfg);
  Serial.println("[LinkBoards] STM32 + Ethernet node booted");
}

void loop() {
  Ethernet.maintain();
  sdk.loop();

  unsigned long now = millis();
  if (lastPubMs == 0 || now - lastPubMs >= 6000UL) {
    lastPubMs = now;
    sdk.sendTelemetry("temperature", 28.2f, "voltage", 24.1f);
  }
}

// =========================================================================
// LinkBoards_Cellular_TinyGSM_mqtt — 4G LTE / NB-IoT Modem (SIM7600, A7670,
// SIM800/7000, Quectel BG95/EC25) on STM32, ESP32, or SAMD via TinyGSM.
// Passes TinyGsmClient directly into <LinkBoardsSDK.h> via setNetworkClient().
// Pair with Web Console -> Cellular SIMs (/sims) for ICCID & data-cap tracking.
// =========================================================================

#define TINY_GSM_MODEM_SIM7600
#define LINKBOARDS_USE_CUSTOM_CLIENT
#include <TinyGsmClient.h>
#include <LinkBoardsSDK.h>

#define APN_NAME     "airtelgprs.com"
#define DEVICE_TOKEN "YOUR_LINKBOARDS_DEVICE_TOKEN"

#if defined(ESP32)
  #define SerialAT Serial2
  #define MODEM_RX 16
  #define MODEM_TX 17
#else
  #define SerialAT Serial1
#endif

TinyGsm modem(SerialAT);
TinyGsmClient gsmClient(modem);
LinkBoardsSDK sdk;
static unsigned long lastPubMs = 0;

void setup() {
  Serial.begin(115200);
#if defined(ESP32)
  SerialAT.begin(115200, SERIAL_8N1, MODEM_RX, MODEM_TX);
#else
  SerialAT.begin(115200);
#endif
  delay(1500);

  Serial.println("[LinkBoards] Initializing 4G LTE modem...");
  modem.restart();
  if (!modem.waitForNetwork(60000L)) {
    Serial.println("[LTE] Network attach timeout");
  }
  if (!modem.gprsConnect(APN_NAME, "", "")) {
    Serial.println("[LTE] APN data session failed");
  }

  sdk.setNetworkClient(gsmClient);

  SDKConfig cfg;
  cfg.mqttHost    = "mqtt.linkboards.in";
  cfg.mqttPort    = 1883;
  cfg.mqttUseTls  = false;
  cfg.deviceToken = DEVICE_TOKEN;

  sdk.onConnect([](bool connected) {
    if (connected) sdk.requestSharedAttributes();
  });
  sdk.begin(cfg);
}

void loop() {
  if (!modem.isGprsConnected()) {
    modem.gprsConnect(APN_NAME, "", "");
  }
  sdk.loop();

  unsigned long now = millis();
  if (lastPubMs == 0 || now - lastPubMs >= 15000UL) {
    lastPubMs = now;
    sdk.sendTelemetry("temperature", 29.1f, "csq", (float)modem.getSignalQuality());
  }
}

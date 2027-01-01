// =========================================================================
// LinkBoards_LoRaWAN_Payload_Format — Compact 6-Byte Binary Uplink Encoder
// For STM32WL, Heltec LoRa 32, RAKwireless WisBlock, or Dragino nodes reporting
// via The Things Stack (TTN) or ChirpStack HTTP Webhook to LinkBoards:
//
// 1. Point TTN / ChirpStack HTTP Webhook at:
//      POST https://linkboards.in/api/v1/<DEVICE_TOKEN>/telemetry
// 2. In LinkBoards Console -> Templates -> Payload Converter, paste:
//      function decode(input) {
//        const hex = input.raw_payload || input.frm_payload_hex || "";
//        const b = [];
//        for (let i = 0; i < hex.length; i += 2) b.push(parseInt(hex.substr(i, 2), 16));
//        if (b.length < 6) return input;
//        const tempRaw = (b[0] << 8) | b[1];
//        const tempSigned = tempRaw >= 0x8000 ? tempRaw - 0x10000 : tempRaw;
//        return {
//          temperature: tempSigned / 100.0,
//          humidity: b[2] / 2.0,
//          battery_mv: (b[3] << 8) | b[4],
//          ch1: (b[5] & 0x01) === 1
//        };
//      }
// =========================================================================

#include <Arduino.h>

void packLinkBoardsLoRaFrame(
  float tempC,
  float humidityPct,
  uint16_t batteryMv,
  bool relayOn,
  uint8_t out[6]
) {
  int16_t tScaled = (int16_t)(tempC * 100.0f);
  uint8_t hScaled = (uint8_t)constrain((int)(humidityPct * 2.0f), 0, 200);

  out[0] = (uint8_t)((tScaled >> 8) & 0xFF);
  out[1] = (uint8_t)(tScaled & 0xFF);
  out[2] = hScaled;
  out[3] = (uint8_t)((batteryMv >> 8) & 0xFF);
  out[4] = (uint8_t)(batteryMv & 0xFF);
  out[5] = relayOn ? 0x01 : 0x00;
}

void setup() {
  Serial.begin(115200);
  delay(500);

  uint8_t frame[6];
  packLinkBoardsLoRaFrame(27.45f, 58.5f, 3980, true, frame);

  Serial.print("[LinkBoards LoRaWAN] 6-byte hex uplink: ");
  for (int i = 0; i < 6; i++) {
    if (frame[i] < 16) Serial.print('0');
    Serial.print(frame[i], HEX);
  }
  Serial.println();
}

void loop() {
  delay(10000);
}

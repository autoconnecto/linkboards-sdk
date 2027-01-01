#pragma once

// ============================================================================
// LinkBoardsPortableSDK.h
//
// Zero-extra-dependency portable LinkBoardsSDK implementation for non-ESP32
// Arduino targets:
//   - ESP8266 (NodeMCU, Wemos D1 Mini) — built-in Wi-Fi + BearSSL MQTTS :8883
//   - RP2040 / RP2350 (Raspberry Pi Pico W / Pico 2 W) — built-in Wi-Fi + MQTTS :8883
//   - Arduino Uno R4 WiFi / Renesas WiFiS3 — built-in Wi-Fi + SSL :8883
//   - STM32, Teensy, SAMD, AVR Mega + W5500/ENC28J60 Ethernet or TinyGSM 4G LTE
//     via sdk.setNetworkClient(Client& netClient)
//
// Speaks standard MQTT 3.1.1 directly to LinkBoards EMQX 5 per-device topics:
//   devices/<DEVICE_TOKEN>/telemetry
//   devices/<DEVICE_TOKEN>/attributes/client
//   devices/<DEVICE_TOKEN>/attributes/shared
//   devices/<DEVICE_TOKEN>/attributes/shared/request
//   devices/<DEVICE_TOKEN>/attributes/shared/response
//   devices/<DEVICE_TOKEN>/rpc/request/+
//   devices/<DEVICE_TOKEN>/rpc/response/<id>
// ============================================================================

#include <Arduino.h>
#include <Client.h>
#include <ArduinoJson.h>

#include "../AutoconnectoIsrgRoots.h"
#include "../core/Callbacks.h"
#include "../core/Config.h"
#include "../core/Logger.h"

#if defined(ESP8266)
  #include <ESP8266WiFi.h>
  #include <WiFiClientSecureBearSSL.h>
  #include <time.h>
  #define LB_HAS_BUILTIN_WIFI 1
  #define LB_WIFI_ESP8266 1
#elif defined(ARDUINO_ARCH_RP2040) && __has_include(<WiFi.h>)
  #include <WiFi.h>
  #include <WiFiClientSecure.h>
  #include <time.h>
  #define LB_HAS_BUILTIN_WIFI 1
  #define LB_WIFI_RP2040 1
#elif defined(ARDUINO_UNOR4_WIFI) || (!defined(ARDUINO_ARCH_STM32) && !defined(ESP32) && !defined(ARDUINO_ARCH_ESP32) && __has_include(<WiFiS3.h>))
  #include <WiFiS3.h>
  #define LB_HAS_BUILTIN_WIFI 1
  #define LB_WIFI_S3 1
#else
  #define LB_HAS_BUILTIN_WIFI 0
#endif

#if defined(ARDUINOJSON_VERSION_MAJOR) && ARDUINOJSON_VERSION_MAJOR >= 7
  #define LB_PORTABLE_JSON_DOC(name, cap) JsonDocument name
#else
  #define LB_PORTABLE_JSON_DOC(name, cap) StaticJsonDocument<cap> name
#endif

class LinkBoardsPortableSDK {
public:
  LinkBoardsPortableSDK() = default;

  /**
   * Supply an external Arduino Client (e.g. EthernetClient on STM32/W5500,
   * TinyGsmClient / TinyGsmClientSecure on SIM7600 / Quectel EC200).
   */
  void setNetworkClient(Client& client) {
    _externalClient = &client;
  }

  void begin(SDKConfig config) {
    _config = config;
    Logger::begin(_config.enableSerialLogs);
    _begun = true;
    _lastPingMs = 0;
    _lastReconnectAttemptMs = 0;
    _backoffMs = 2000;

    ensureNetwork();
    connectMqtt();
  }

  void loop() {
    if (!_begun) return;

    if (!ensureNetwork()) {
      handleDisconnect();
      return;
    }

    Client* c = activeClient();
    if (!c) return;

    if (!_mqttConnected || !c->connected()) {
      if (_mqttConnected) {
        handleDisconnect();
      }
      unsigned long now = millis();
      if (_lastReconnectAttemptMs == 0 || (now - _lastReconnectAttemptMs) >= _backoffMs) {
        _lastReconnectAttemptMs = now;
        if (connectMqtt()) {
          _backoffMs = 2000;
        } else if (_backoffMs < 30000UL) {
          _backoffMs = min(30000UL, _backoffMs * 2UL);
        }
      }
      return;
    }

    pumpIncoming(*c);

    unsigned long now = millis();
    if (now - _lastPingMs >= 25000UL) {
      _lastPingMs = now;
      const uint8_t pingReq[2] = { 0xC0, 0x00 };
      c->write(pingReq, 2);
    }
  }

  bool connected() const {
    return _mqttConnected;
  }

  bool isNetworkUp() {
#if LB_HAS_BUILTIN_WIFI
    if (_externalClient == nullptr) {
      return WiFi.status() == WL_CONNECTED;
    }
#endif
    return _externalClient != nullptr;
  }

  int getNetworkRssi() {
#if LB_HAS_BUILTIN_WIFI
    if (_externalClient == nullptr && WiFi.status() == WL_CONNECTED) {
      return (int)WiFi.RSSI();
    }
#endif
    return 0;
  }

  bool isUsingWSS() const { return false; }
  bool isUsingMQTTS() const { return _config.mqttUseTls && _externalClient == nullptr; }
  String activeTransport() const { return isUsingMQTTS() ? String("MQTTS") : String("MQTT"); }

  void onAttributeUpdate(AttributeCallback cb) { _attrCb = cb; }
  void onAttributeStringUpdate(AttributeStringCallback cb) { _attrStrCb = cb; }
  void onConnect(ConnectionCallback cb) { _connectCb = cb; }
  void onDisconnect(ConnectionCallback cb) { _disconnectCb = cb; }
  void onRPC(RPCCallback cb) { _rpcCb = cb; }

  bool sendTelemetryJson(const String& json) {
    return mqttPublish(topicPath("/telemetry"), json);
  }

  bool sendTelemetry(JsonDocument& doc) {
    String out;
    serializeJson(doc, out);
    return sendTelemetryJson(out);
  }

  bool sendTelemetry(const String& key, float value) {
    LB_PORTABLE_JSON_DOC(doc, 96);
    doc[key] = value;
    return sendTelemetry(doc);
  }

  bool sendTelemetry(const String& k1, float v1, const String& k2, float v2) {
    LB_PORTABLE_JSON_DOC(doc, 160);
    doc[k1] = v1;
    doc[k2] = v2;
    return sendTelemetry(doc);
  }

  bool sendTelemetry(const String& k1, float v1, const String& k2, float v2, const String& k3, float v3) {
    LB_PORTABLE_JSON_DOC(doc, 224);
    doc[k1] = v1;
    doc[k2] = v2;
    doc[k3] = v3;
    return sendTelemetry(doc);
  }

  bool sendClientAttribute(const String& key, float value) {
    LB_PORTABLE_JSON_DOC(doc, 96);
    doc[key] = value;
    return sendClientAttributes(doc);
  }

  bool sendClientAttributes(JsonDocument& doc) {
    String out;
    serializeJson(doc, out);
    return mqttPublish(topicPath("/attributes/client"), out);
  }

  void requestSharedAttributes() {
    requestSharedAttributes(_config.sharedAttributeKeys);
  }

  void requestSharedAttributes(const String& keys) {
    LB_PORTABLE_JSON_DOC(doc, 160);
    doc["requestId"] = (uint32_t)(millis() & 0xFFFFu) + 1u;
    if (keys.length() > 0) {
      doc["sharedKeys"] = keys;
    }
    String out;
    serializeJson(doc, out);
    mqttPublish(topicPath("/attributes/shared/request"), out);
  }

  bool replyRPC(JsonDocument& doc) {
    if (_lastRpcId.length() == 0) return false;
    String out;
    serializeJson(doc, out);
    return mqttPublish(topicPath("/rpc/response/") + _lastRpcId, out);
  }

  bool replyRPC(bool success) {
    LB_PORTABLE_JSON_DOC(doc, 64);
    doc["ok"] = success;
    return replyRPC(doc);
  }

private:
  SDKConfig _config;
  Client* _externalClient = nullptr;

#if defined(LB_WIFI_ESP8266)
  BearSSL::WiFiClientSecure _tlsClient;
  BearSSL::X509List* _trustAnchors = nullptr;
  WiFiClient _tcpClient;
#elif defined(LB_WIFI_RP2040)
  WiFiClientSecure _tlsClient;
  WiFiClient _tcpClient;
#elif defined(LB_WIFI_S3)
  WiFiSSLClient _tlsClient;
  WiFiClient _tcpClient;
#endif

  bool _begun = false;
  bool _ntpSynced = false;
  bool _mqttConnected = false;
  unsigned long _lastPingMs = 0;
  unsigned long _lastReconnectAttemptMs = 0;
  unsigned long _backoffMs = 2000;
  uint16_t _nextPacketId = 1;
  String _lastRpcId;

  AttributeCallback _attrCb = nullptr;
  AttributeStringCallback _attrStrCb = nullptr;
  ConnectionCallback _connectCb = nullptr;
  ConnectionCallback _disconnectCb = nullptr;
  RPCCallback _rpcCb = nullptr;

  String topicPath(const char* suffix) const {
    return String("devices/") + _config.deviceToken + suffix;
  }

  Client* activeClient() {
    if (_externalClient != nullptr) return _externalClient;
#if LB_HAS_BUILTIN_WIFI
    if (_config.mqttUseTls) return &_tlsClient;
    return &_tcpClient;
#else
    return nullptr;
#endif
  }

  bool ensureNetwork() {
    if (_externalClient != nullptr) return true;
#if LB_HAS_BUILTIN_WIFI
    if (WiFi.status() == WL_CONNECTED) return true;
    if (_config.wifiSSID.length() == 0) return false;

    Logger::info("Connecting WiFi...");
  #if defined(LB_WIFI_ESP8266) || defined(LB_WIFI_RP2040)
    WiFi.mode(WIFI_STA);
  #endif
    WiFi.begin(_config.wifiSSID.c_str(), _config.wifiPassword.c_str());

    unsigned long start = millis();
    unsigned long timeout = _config.wifiConnectTimeoutMs > 0 ? _config.wifiConnectTimeoutMs : 15000UL;
    while (WiFi.status() != WL_CONNECTED && (millis() - start) < timeout) {
      delay(250);
    }
    if (WiFi.status() != WL_CONNECTED) {
      Logger::warn("WiFi connect timeout");
      return false;
    }

  #if (defined(LB_WIFI_ESP8266) || defined(LB_WIFI_RP2040))
    if (_config.mqttUseTls && !_config.allowInsecureTLS && !_ntpSynced) {
      configTime(0, 0, "pool.ntp.org", "time.nist.gov");
      unsigned long ntpStart = millis();
      while (time(nullptr) < 1700000000 && (millis() - ntpStart) < 8000UL) {
        delay(200);
      }
      _ntpSynced = (time(nullptr) >= 1700000000);
    }
  #endif
    return true;
#else
    return false;
#endif
  }

  void configureTlsIfNeeded() {
    if (_externalClient != nullptr || !_config.mqttUseTls) return;
#if defined(LB_WIFI_ESP8266)
    _tlsClient.setBufferSizes(2048, 1024);
    if (_config.allowInsecureTLS) {
      _tlsClient.setInsecure();
    } else {
      if (_trustAnchors == nullptr) {
        _trustAnchors = new BearSSL::X509List(_config.rootCA ? _config.rootCA : AUTOCONNECTO_ROOT_CA);
      }
      _tlsClient.setTrustAnchors(_trustAnchors);
    }
#elif defined(LB_WIFI_RP2040)
    if (_config.allowInsecureTLS) {
      _tlsClient.setInsecure();
    } else {
      _tlsClient.setCACert(_config.rootCA ? _config.rootCA : AUTOCONNECTO_ROOT_CA);
    }
#endif
  }

  void handleDisconnect() {
    if (_mqttConnected) {
      _mqttConnected = false;
      Client* c = activeClient();
      if (c) c->stop();
      Logger::warn("SDK Disconnected");
      if (_disconnectCb) _disconnectCb(false);
    }
  }

  static size_t encodeVarLen(size_t len, uint8_t out[4]) {
    size_t idx = 0;
    do {
      uint8_t byte = (uint8_t)(len % 128u);
      len /= 128u;
      if (len > 0) byte |= 0x80u;
      out[idx++] = byte;
    } while (len > 0 && idx < 4);
    return idx;
  }

  static void writeMqttStr(Client& c, const String& s) {
    uint16_t n = (uint16_t)s.length();
    uint8_t hdr[2] = { (uint8_t)(n >> 8), (uint8_t)(n & 0xFF) };
    c.write(hdr, 2);
    if (n > 0) c.write((const uint8_t*)s.c_str(), n);
  }

  bool connectMqtt() {
    Client* c = activeClient();
    if (!c || _config.mqttHost.length() == 0 || _config.deviceToken.length() == 0) {
      return false;
    }

    c->stop();
    configureTlsIfNeeded();

    uint16_t port = _config.mqttPort > 0 ? _config.mqttPort : (_config.mqttUseTls ? 8883 : 1883);
    if (!c->connect(_config.mqttHost.c_str(), port)) {
      Logger::warn("MQTT socket connect failed");
      return false;
    }

    String clientId = String("lb-") + String((uint32_t)millis(), HEX);
    const String& user = _config.deviceToken;
    const String& pass = _config.deviceToken;

    // Variable header (10 bytes: "MQTT", level 4, flags 0xC2 = user+pass+clean, keepalive 45s)
    const uint8_t varHdr[10] = { 0x00, 0x04, 'M', 'Q', 'T', 'T', 0x04, 0xC2, 0x00, 45 };
    size_t remLen = 10 + (2 + clientId.length()) + (2 + user.length()) + (2 + pass.length());
    uint8_t vl[4];
    size_t vlBytes = encodeVarLen(remLen, vl);

    uint8_t typeByte = 0x10;
    c->write(&typeByte, 1);
    c->write(vl, vlBytes);
    c->write(varHdr, 10);
    writeMqttStr(*c, clientId);
    writeMqttStr(*c, user);
    writeMqttStr(*c, pass);

    // Wait up to 6s for CONNACK (0x20, 0x02, flags, rc)
    uint8_t ack[4] = { 0 };
    size_t got = 0;
    unsigned long waitStart = millis();
    while (got < 4 && (millis() - waitStart) < 6000UL) {
      if (c->available()) {
        int b = c->read();
        if (b >= 0) ack[got++] = (uint8_t)b;
      } else {
        delay(10);
      }
    }
    if (got < 4 || (ack[0] & 0xF0) != 0x20 || ack[3] != 0x00) {
      Logger::warn("MQTT CONNACK refused or timed out");
      c->stop();
      return false;
    }

    _mqttConnected = true;
    _lastPingMs = millis();

    mqttSubscribe(*c, topicPath("/attributes/shared"));
    mqttSubscribe(*c, topicPath("/attributes/shared/response"));
    mqttSubscribe(*c, topicPath("/rpc/request/+"));

    Logger::info("SDK Connected");
    if (_connectCb) _connectCb(true);
    return true;
  }

  void mqttSubscribe(Client& c, const String& topic) {
    uint16_t pid = _nextPacketId++;
    if (_nextPacketId == 0) _nextPacketId = 1;
    size_t remLen = 2 + (2 + topic.length()) + 1;
    uint8_t vl[4];
    size_t vlBytes = encodeVarLen(remLen, vl);
    uint8_t typeByte = 0x82; // SUBSCRIBE QoS 1 framing
    uint8_t pidBytes[2] = { (uint8_t)(pid >> 8), (uint8_t)(pid & 0xFF) };
    uint8_t qos = 0x00;

    c.write(&typeByte, 1);
    c.write(vl, vlBytes);
    c.write(pidBytes, 2);
    writeMqttStr(c, topic);
    c.write(&qos, 1);
  }

  bool mqttPublish(const String& topic, const String& payload) {
    Client* c = activeClient();
    if (!_mqttConnected || !c || !c->connected()) return false;
    size_t remLen = (2 + topic.length()) + payload.length();
    uint8_t vl[4];
    size_t vlBytes = encodeVarLen(remLen, vl);
    uint8_t typeByte = 0x30; // PUBLISH QoS 0
    c->write(&typeByte, 1);
    c->write(vl, vlBytes);
    writeMqttStr(*c, topic);
    if (payload.length() > 0) {
      c->write((const uint8_t*)payload.c_str(), payload.length());
    }
    _lastPingMs = millis();
    return true;
  }

  static int readByteWithTimeout(Client& c, unsigned long timeoutMs = 1500UL) {
    unsigned long t0 = millis();
    while ((millis() - t0) < timeoutMs) {
      if (c.available()) {
        int b = c.read();
        if (b >= 0) return b;
      }
      delay(2);
    }
    return -1;
  }

  void pumpIncoming(Client& c) {
    int guard = 0;
    while (c.available() && guard++ < 8) {
      int hdr = c.read();
      if (hdr < 0) return;

      size_t mult = 1;
      size_t remLen = 0;
      for (int i = 0; i < 4; i++) {
        int enc = readByteWithTimeout(c);
        if (enc < 0) return;
        remLen += (size_t)(enc & 0x7F) * mult;
        if ((enc & 0x80) == 0) break;
        mult *= 128;
      }

      uint8_t pktType = (uint8_t)(hdr & 0xF0);
      if (pktType != 0x30) {
        // Drain SUBACK / PINGRESP / other control packets
        for (size_t i = 0; i < remLen; i++) {
          if (readByteWithTimeout(c) < 0) return;
        }
        continue;
      }

      if (remLen < 2) continue;
      int thHi = readByteWithTimeout(c);
      int thLo = readByteWithTimeout(c);
      if (thHi < 0 || thLo < 0) return;
      uint16_t topicLen = (uint16_t)((thHi << 8) | thLo);
      if ((size_t)(2 + topicLen) > remLen) {
        for (size_t i = 2; i < remLen; i++) readByteWithTimeout(c);
        continue;
      }

      String topic;
      topic.reserve(topicLen);
      for (uint16_t i = 0; i < topicLen; i++) {
        int ch = readByteWithTimeout(c);
        if (ch < 0) return;
        topic += (char)ch;
      }

      size_t consumed = 2 + topicLen;
      uint8_t qos = (uint8_t)((hdr >> 1) & 0x03);
      if (qos > 0) {
        if (consumed + 2 > remLen) return;
        readByteWithTimeout(c);
        readByteWithTimeout(c);
        consumed += 2;
      }

      size_t payLen = remLen - consumed;
      if (payLen > 2048) {
        for (size_t i = 0; i < payLen; i++) readByteWithTimeout(c);
        continue;
      }
      String payload;
      payload.reserve(payLen);
      for (size_t i = 0; i < payLen; i++) {
        int ch = readByteWithTimeout(c);
        if (ch < 0) return;
        payload += (char)ch;
      }

      dispatchPublish(topic, payload);
    }
  }

  void dispatchSharedObject(JsonObject obj) {
    for (JsonPair kv : obj) {
      String key = String(kv.key().c_str());
      JsonVariant v = kv.value();
      if (v.is<bool>()) {
        bool b = v.as<bool>();
        if (_attrCb) _attrCb(key, b ? 1.0f : 0.0f);
        if (_attrStrCb) _attrStrCb(key, b ? String("true") : String("false"));
      } else if (v.is<float>() || v.is<int>() || v.is<long>() || v.is<double>()) {
        float f = v.as<float>();
        if (_attrCb) _attrCb(key, f);
        if (_attrStrCb) _attrStrCb(key, String(f));
      } else if (v.is<const char*>()) {
        String s = String(v.as<const char*>());
        if (_attrStrCb) _attrStrCb(key, s);
        if (_attrCb) {
          if (s.equalsIgnoreCase("true") || s.equalsIgnoreCase("on")) {
            _attrCb(key, 1.0f);
          } else if (s.equalsIgnoreCase("false") || s.equalsIgnoreCase("off")) {
            _attrCb(key, 0.0f);
          } else if (s.length() > 0 && (isDigit(s[0]) || s[0] == '-' || s[0] == '.')) {
            _attrCb(key, s.toFloat());
          }
        }
      }
    }
  }

  void dispatchPublish(const String& topic, const String& payload) {
    LB_PORTABLE_JSON_DOC(doc, 1024);
    if (deserializeJson(doc, payload) != DeserializationError::Ok) return;

    int rpcIdx = topic.indexOf("/rpc/request/");
    if (rpcIdx > 0) {
      _lastRpcId = topic.substring(rpcIdx + 13);
      if (_rpcCb) {
        String method = String(doc["method"] | "");
        JsonObject params = doc["params"].is<JsonObject>()
          ? doc["params"].as<JsonObject>()
          : doc.as<JsonObject>();
        _rpcCb(method, params);
      }
      return;
    }

    if (topic.endsWith("/attributes/shared") || topic.endsWith("/attributes/shared/response")) {
      if (doc["shared"].is<JsonObject>()) {
        dispatchSharedObject(doc["shared"].as<JsonObject>());
      } else if (doc.is<JsonObject>()) {
        dispatchSharedObject(doc.as<JsonObject>());
      }
    }
  }
};

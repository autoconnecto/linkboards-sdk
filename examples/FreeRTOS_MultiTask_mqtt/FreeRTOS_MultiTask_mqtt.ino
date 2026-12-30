// =============================================================
// FreeRTOS_MultiTask_mqtt — Dual-Core ESP32 FreeRTOS Industrial Reference
//
// Demonstrates deterministic multi-task FreeRTOS firmware on ESP32 using:
//   - Core 1 Sensor / Control Task (vSensorSamplerTask): samples field inputs
//     at fixed cadence via vTaskDelayUntil() and pushes readings into a
//     16-slot FreeRTOS QueueHandle_t without ever blocking on Wi-Fi or TLS.
//   - Core 0 Network / Cloud Task (vCloudTransportTask): drains the telemetry
//     queue, drives MQTTS/WSS keepalive, and reports per-task FreeRTOS stack
//     high-water marks (rtos_sensor_hwm_words, rtos_cloud_hwm_words).
//   - FreeRTOS Mutex (SemaphoreHandle_t): guards shared actuator state
//     (channel1, channel2, setpoint_c) across tasks and callbacks.
//   - Zero-malloc ISO C99 RTOS core (<rtos/autoconnecto_rtos.h>): verifies
//     topic classification & 8-slot QoS 1 RPC requestId deduplication.
//
// Compatible with BOARD_VERIFY.md checks (B2 telemetry, B3 shared->client
// switch confirm, B4/B5 RPC ping / set_channel_state / getStatus, B8 drop).
// =============================================================

#include <WiFi.h>
#include <AutoconnectoSDK.h>
#include <ArduinoJson.h>
#include <rtos/autoconnecto_rtos.h>

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

// ---- Enter your Wi-Fi / device credentials below (never commit live secrets) ----
#define WIFI_SSID     "YOUR_WIFI_SSID"
#define WIFI_PASSWORD "YOUR_WIFI_PASSWORD"
#define DEVICE_TOKEN  "YOUR_DEVICE_TOKEN"

#define RELAY_PIN_1   2
#define RELAY_PIN_2   4
#define SAMPLE_PERIOD_MS 30000UL

struct TelemetrySample {
  float temperature_c;
  float humidity_pct;
  float voltage_v;
  float current_a;
  float power_w;
  uint32_t seq;
  uint32_t uptime_s;
};

struct ActuatorState {
  bool channel1;
  bool channel2;
  float setpoint_c;
};

static AutoconnectoSDK sdk;
static QueueHandle_t s_telQueue = nullptr;
static SemaphoreHandle_t s_stateMutex = nullptr;
static TaskHandle_t s_sensorTaskHandle = nullptr;
static TaskHandle_t s_cloudTaskHandle = nullptr;

static ActuatorState s_state = {false, false, 24.0f};
static ac_rtos_rpc_dedup_t s_rpcDedup;
static volatile uint32_t s_reconnectCount = 0;
static volatile unsigned long s_dropUntilMs = 0;

static void applyActuatorChannel(int ch, bool on, bool publishConfirm) {
  if (ch < 1 || ch > 2) return;
  if (xSemaphoreTake(s_stateMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    if (ch == 1) s_state.channel1 = on;
    if (ch == 2) s_state.channel2 = on;
    xSemaphoreGive(s_stateMutex);
  }
  digitalWrite(ch == 1 ? RELAY_PIN_1 : RELAY_PIN_2, on ? HIGH : LOW);
  if (publishConfirm) {
    sdk.sendClientAttribute("channel" + String(ch), on ? 1.0f : 0.0f);
  }
  Serial.printf("[RTOS-ATTR] channel%d = %s\n", ch, on ? "ON" : "OFF");
}

static void onSharedAttrNumeric(const String& key, float val) {
  Serial.printf("[RTOS-ATTR] shared %s = %.2f\n", key.c_str(), val);
  if (key == "channel1") {
    applyActuatorChannel(1, val > 0.5f, true);
    return;
  }
  if (key == "channel2") {
    applyActuatorChannel(2, val > 0.5f, true);
    return;
  }
  if (key == "setpoint_c") {
    if (xSemaphoreTake(s_stateMutex, pdMS_TO_TICKS(100)) == pdTRUE) {
      s_state.setpoint_c = val;
      xSemaphoreGive(s_stateMutex);
    }
    sdk.sendClientAttribute("setpoint_c", val);
    return;
  }
  sdk.sendClientAttribute(key, val);
}

static void onCloudConnected(bool) {
  Serial.printf("[RTOS-NET] Connected (reconnects=%lu)\n", (unsigned long)s_reconnectCount);
  sdk.requestSharedAttributes("channel1,channel2,setpoint_c");

  JsonDocument bootDoc;
  bootDoc["rtos"] = "FreeRTOS-ESP32";
  bootDoc["rtos_core_ver"] = AC_RTOS_CORE_VERSION;
  sdk.sendClientAttributes(bootDoc);
}

static void onCloudDisconnected(bool) {
  s_reconnectCount++;
  Serial.println("[RTOS-NET] Disconnected");
}

static void onRpcCommand(const String& method, JsonObject payload) {
  String reqId = payload["requestId"] | "";
  if (reqId.length() > 0) {
    const char* cached = ac_rtos_rpc_dedup_find(&s_rpcDedup, reqId.c_str(), reqId.length());
    if (cached != nullptr) {
      JsonDocument cachedDoc;
      if (deserializeJson(cachedDoc, cached) == DeserializationError::Ok) {
        Serial.printf("[RTOS-RPC] dedup replay requestId=%s\n", reqId.c_str());
        sdk.replyRPC(cachedDoc);
        return;
      }
    }
  }

  Serial.printf("[RTOS-RPC] method=%s\n", method.c_str());
  JsonObject params = payload["params"].as<JsonObject>();
  JsonDocument reply;

  if (method == "set_channel_state" || method == "relay_set") {
    int ch = params["channel"] | 1;
    bool st = false;
    if (params["state"].is<bool>()) {
      st = params["state"].as<bool>();
    } else {
      st = ((int)(params["state"] | 0)) > 0;
    }
    if (ch < 1 || ch > 2) {
      reply["success"] = false;
      reply["error"] = "channel_out_of_range";
    } else {
      applyActuatorChannel(ch, st, true);
      reply["success"] = true;
      reply["channel"] = ch;
      reply["state"] = st ? 1 : 0;
    }
  } else if (method == "ping") {
    reply["success"] = true;
    reply["pong"] = true;
    reply["rtos"] = "FreeRTOS";
    reply["uptime_s"] = (uint32_t)(millis() / 1000UL);
  } else if (method == "getStatus" || method == "get_status") {
    ActuatorState snap = {false, false, 24.0f};
    if (xSemaphoreTake(s_stateMutex, pdMS_TO_TICKS(50)) == pdTRUE) {
      snap = s_state;
      xSemaphoreGive(s_stateMutex);
    }
    reply["success"] = true;
    reply["rtos"] = "FreeRTOS";
    reply["channel1"] = snap.channel1;
    reply["channel2"] = snap.channel2;
    reply["setpoint_c"] = snap.setpoint_c;
    reply["freeHeap"] = ESP.getFreeHeap();
    reply["queueWaiting"] = (uint32_t)uxQueueMessagesWaiting(s_telQueue);
    reply["sensorStackHwmWords"] = s_sensorTaskHandle ? (uint32_t)uxTaskGetStackHighWaterMark(s_sensorTaskHandle) : 0;
    reply["cloudStackHwmWords"] = s_cloudTaskHandle ? (uint32_t)uxTaskGetStackHighWaterMark(s_cloudTaskHandle) : 0;
  } else if (method == "drop_network") {
    int sec = params["seconds"] | 8;
    if (sec < 3) sec = 3;
    if (sec > 30) sec = 30;
    reply["success"] = true;
    reply["dropping_s"] = sec;
    s_dropUntilMs = millis() + (unsigned long)sec * 1000UL;
  } else {
    reply["success"] = false;
    reply["error"] = "unknown_method";
  }

  if (reqId.length() > 0) {
    char serialized[AC_RTOS_RPC_RESP_MAX_LEN];
    size_t n = serializeJson(reply, serialized, sizeof(serialized));
    if (n > 0 && n < sizeof(serialized)) {
      (void)ac_rtos_rpc_dedup_record(&s_rpcDedup, reqId.c_str(), reqId.length(), serialized);
    }
  }
  sdk.replyRPC(reply);
}

// Core 1 deterministic sampling task (never touches Wi-Fi or TLS sockets)
static void vSensorSamplerTask(void* arg) {
  (void)arg;
  TickType_t lastWake = xTaskGetTickCount();
  uint32_t seq = 0;

  for (;;) {
    TelemetrySample s;
    seq++;
    s.temperature_c = 24.0f + (float)(seq % 7U) * 0.4f;
    s.humidity_pct  = 48.0f + (float)(seq % 11U) * 1.1f;
    s.voltage_v     = 230.5f + (float)((int)(seq % 5U) - 2) * 0.6f;
    s.current_a     = 3.4f + (float)(seq % 4U) * 0.25f;
    s.power_w       = s.voltage_v * s.current_a;
    s.seq           = seq;
    s.uptime_s      = (uint32_t)(millis() / 1000UL);

    if (xQueueSend(s_telQueue, &s, 0) != pdTRUE) {
      // Queue full during extended WAN outage: drop oldest and push freshest
      TelemetrySample discarded;
      (void)xQueueReceive(s_telQueue, &discarded, 0);
      (void)xQueueSend(s_telQueue, &s, 0);
    }

    vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(SAMPLE_PERIOD_MS));
  }
}

// Core 0 network & cloud transport task
static void vCloudTransportTask(void* arg) {
  (void)arg;
  unsigned long lastDiagMs = 0;

  for (;;) {
    if (s_dropUntilMs != 0 && millis() < s_dropUntilMs) {
      if (WiFi.status() == WL_CONNECTED) {
        Serial.println("[RTOS-NET] Simulated Wi-Fi drop start");
        WiFi.disconnect(false, false);
      }
      vTaskDelay(pdMS_TO_TICKS(250));
      continue;
    } else if (s_dropUntilMs != 0 && millis() >= s_dropUntilMs) {
      s_dropUntilMs = 0;
      Serial.println("[RTOS-NET] Simulated Wi-Fi drop window ended");
    }

    sdk.loop();

    if (sdk.connected()) {
      TelemetrySample sample;
      while (xQueueReceive(s_telQueue, &sample, 0) == pdTRUE) {
        JsonDocument doc;
        doc["temperature"] = sample.temperature_c;
        doc["humidity"]    = sample.humidity_pct;
        doc["voltage1"]    = sample.voltage_v;
        doc["current"]     = sample.current_a;
        doc["power"]       = sample.power_w;
        doc["rtos_seq"]    = sample.seq;
        doc["board_uptime"] = sample.uptime_s;
        if (sdk.sendTelemetry(doc)) {
          Serial.printf("[RTOS-TEL] seq=%lu temp=%.1f power=%.1f\n",
                        (unsigned long)sample.seq, sample.temperature_c, sample.power_w);
        }
      }

      if (millis() - lastDiagMs >= 60000UL) {
        lastDiagMs = millis();
        JsonDocument health;
        health["freeHeap"] = ESP.getFreeHeap();
        health["rtos_sensor_hwm_words"] = s_sensorTaskHandle ? (uint32_t)uxTaskGetStackHighWaterMark(s_sensorTaskHandle) : 0;
        health["rtos_cloud_hwm_words"]  = s_cloudTaskHandle ? (uint32_t)uxTaskGetStackHighWaterMark(s_cloudTaskHandle) : 0;
        health["reconnects"] = (uint32_t)s_reconnectCount;
        sdk.sendClientAttributes(health);
      }
    }

    vTaskDelay(pdMS_TO_TICKS(50));
  }
}

static bool verifyRtosCoreOnSilicon() {
  char buf[AC_RTOS_MAX_TOPIC_LEN];
  if (ac_rtos_topic_telemetry("tok_probe", buf, sizeof(buf)) != AC_RTOS_OK) return false;
  if (strcmp(buf, "devices/tok_probe/telemetry") != 0) return false;

  const char* reqId = nullptr;
  size_t reqLen = 0;
  const char* rpcTopic = "devices/tok_probe/rpc/request/4201";
  if (ac_rtos_classify_topic("tok_probe", rpcTopic, strlen(rpcTopic), &reqId, &reqLen) != AC_TOPIC_RPC_REQUEST) return false;
  if (reqLen != 4 || memcmp(reqId, "4201", 4) != 0) return false;

  bool ch1 = false;
  const char* sampleJson = "{\"method\":\"set_channel_state\",\"channel1\":true}";
  if (ac_rtos_json_get_bool(sampleJson, strlen(sampleJson), "channel1", &ch1) != AC_RTOS_OK || !ch1) return false;

  if (ac_rtos_build_ota_chunk_path(AC_OTA_KIND_FIRMWARE, "tok_probe", "app", "1.0.0", 4096, 0, buf, sizeof(buf)) != AC_RTOS_OK) return false;
  return strstr(buf, "/api/v1/tok_probe/firmware?") != nullptr;
}

void setup() {
  Serial.begin(115200);
  delay(300);

  pinMode(RELAY_PIN_1, OUTPUT);
  pinMode(RELAY_PIN_2, OUTPUT);
  digitalWrite(RELAY_PIN_1, LOW);
  digitalWrite(RELAY_PIN_2, LOW);

  ac_rtos_rpc_dedup_init(&s_rpcDedup);

  // Execute C99 RTOS protocol core self-test directly on silicon at boot
  Serial.printf("[RTOS-BOOT] C99 core v%s self-test %s\n",
                AC_RTOS_CORE_VERSION,
                verifyRtosCoreOnSilicon() ? "PASS" : "FAIL");

  s_telQueue = xQueueCreate(16, sizeof(TelemetrySample));
  s_stateMutex = xSemaphoreCreateMutex();

  SDKConfig config;
  config.wifiSSID         = WIFI_SSID;
  config.wifiPassword     = WIFI_PASSWORD;
  config.deviceToken      = DEVICE_TOKEN;
  config.mqttHost         = AC_RTOS_DEFAULT_MQTT_HOST;
  config.mqttPort         = AC_RTOS_DEFAULT_MQTTS_PORT;
  config.mqttUseTls       = true;
  config.allowInsecureTLS = false;
  config.rootCA           = AUTOCONNECTO_ROOT_CA;

  sdk.onConnect(onCloudConnected);
  sdk.onDisconnect(onCloudDisconnected);
  sdk.onAttributeUpdate(onSharedAttrNumeric);
  sdk.onRPC(onRpcCommand);

  sdk.begin(config);

  xTaskCreatePinnedToCore(vSensorSamplerTask, "ac_sensor", 4096, nullptr, 2, &s_sensorTaskHandle, 1);
  xTaskCreatePinnedToCore(vCloudTransportTask, "ac_cloud", 8192, nullptr, 3, &s_cloudTaskHandle, 0);
}

void loop() {
  // All runtime work executes inside dedicated FreeRTOS tasks; yield idle loop.
  vTaskDelay(pdMS_TO_TICKS(1000));
}

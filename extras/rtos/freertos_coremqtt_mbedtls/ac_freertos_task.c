/**
 * ac_freertos_task.c
 *
 * Production FreeRTOS + coreMQTT + mbedTLS task for Autoconnecto MQTTS (:8883).
 *
 * Demonstrates:
 *  1. Non-blocking FreeRTOS QueueHandle_t decoupling real-time control/Modbus
 *     tasks from network TLS latency.
 *  2. MQTTS (:8883) authentication (username = clientId = deviceToken) with
 *     ISRG Root X1+X2 CA bundle (AC_ISRG_ROOTS_PEM).
 *  3. Self-healing power-cycle loop: subscribes to devices/{token}/attributes/shared,
 *     applies channel1 & setpoint_c to hardware, and publishes confirmation to
 *     devices/{token}/attributes/client.
 *  4. QoS 1 RPC command handling on devices/{token}/rpc/request/+ with an 8-slot
 *     deduplication ring so broker retries never double-actuate relays.
 *
 * Code review + static only — not board-verified.
 */
#include "ac_freertos_task.h"

#include "../core/autoconnecto_isrg_roots_c.h"
#include "../core/autoconnecto_rtos.h"

#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"
#include "core_mqtt.h"

#include <stdio.h>
#include <string.h>

#define AC_TELEMETRY_QUEUE_DEPTH   16U
#define AC_MQTT_FIXED_BUF_BYTES    2048U
#define AC_KEEPALIVE_SECONDS       60U
#define AC_PROCESS_LOOP_SLICE_MS   250U

static ac_freertos_config_t s_cfg;
static char s_token[96];
static QueueHandle_t s_tel_queue = NULL;
static uint8_t s_mqtt_buf[AC_MQTT_FIXED_BUF_BYTES];
static MQTTContext_t s_mqtt_ctx;
static ac_rtos_rpc_dedup_t s_rpc_dedup;

static bool s_relay1_state = false;
static double s_setpoint_c = 24.0;

static uint32_t prv_get_time_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static int32_t prv_transport_recv(NetworkContext_t *pNetworkContext,
                                  void *pBuffer,
                                  size_t bytesToRecv)
{
    if (s_cfg.tls_recv_cb == NULL) {
        return -1;
    }
    return s_cfg.tls_recv_cb((void *)pNetworkContext, pBuffer, bytesToRecv);
}

static int32_t prv_transport_send(NetworkContext_t *pNetworkContext,
                                  const void *pBuffer,
                                  size_t bytesToSend)
{
    if (s_cfg.tls_send_cb == NULL) {
        return -1;
    }
    return s_cfg.tls_send_cb((void *)pNetworkContext, pBuffer, bytesToSend);
}

static bool prv_publish_json(const char *topic, const char *json_payload)
{
    MQTTPublishInfo_t pub;
    memset(&pub, 0, sizeof(pub));
    pub.qos = MQTTQoS1;
    pub.retain = false;
    pub.pTopicName = topic;
    pub.topicNameLength = (uint16_t)strlen(topic);
    pub.pPayload = json_payload;
    pub.payloadLength = strlen(json_payload);

    uint16_t pkt_id = MQTT_GetPacketId(&s_mqtt_ctx);
    return (MQTT_Publish(&s_mqtt_ctx, &pub, pkt_id) == MQTTSuccess);
}

static void prv_handle_shared_attributes(const char *payload, size_t payload_len)
{
    bool changed = false;
    bool next_relay = false;
    double next_setpoint = 0.0;

    if (ac_rtos_json_get_bool(payload, payload_len, "channel1", &next_relay) == AC_RTOS_OK) {
        if (s_cfg.apply_relay_cb == NULL || s_cfg.apply_relay_cb(1U, next_relay)) {
            s_relay1_state = next_relay;
            changed = true;
        }
    }
    if (ac_rtos_json_get_double(payload, payload_len, "setpoint_c", &next_setpoint) == AC_RTOS_OK) {
        if (s_cfg.apply_setpoint_cb == NULL || s_cfg.apply_setpoint_cb(next_setpoint)) {
            s_setpoint_c = next_setpoint;
            changed = true;
        }
    }

    if (changed) {
        char client_topic[AC_RTOS_MAX_TOPIC_LEN];
        char confirm_json[160];
        if (ac_rtos_topic_client_attrs(s_token, client_topic, sizeof(client_topic)) == AC_RTOS_OK) {
            int n = snprintf(confirm_json, sizeof(confirm_json),
                             "{\"channel1\":%s,\"setpoint_c\":%.2f}",
                             s_relay1_state ? "true" : "false",
                             s_setpoint_c);
            if (n > 0 && (size_t)n < sizeof(confirm_json)) {
                (void)prv_publish_json(client_topic, confirm_json);
            }
        }
    }
}

static void prv_handle_rpc_request(const char *req_id, size_t req_id_len,
                                   const char *payload, size_t payload_len)
{
    char resp_topic[AC_RTOS_MAX_TOPIC_LEN];
    if (ac_rtos_topic_rpc_response(s_token, req_id, req_id_len,
                                   resp_topic, sizeof(resp_topic)) != AC_RTOS_OK) {
        return;
    }

    /* Idempotent replay on QoS 1 broker redelivery */
    const char *cached = ac_rtos_rpc_dedup_find(&s_rpc_dedup, req_id, req_id_len);
    if (cached != NULL) {
        (void)prv_publish_json(resp_topic, cached);
        return;
    }

    char method[48];
    char reply[AC_RTOS_RPC_RESP_MAX_LEN];
    if (ac_rtos_json_get_string(payload, payload_len, "method", method, sizeof(method)) != AC_RTOS_OK) {
        snprintf(reply, sizeof(reply), "{\"success\":false,\"error\":\"missing_method\"}");
    } else if (strcmp(method, "set_channel_state") == 0 || strcmp(method, "relay_set") == 0) {
        bool target = false;
        if (ac_rtos_json_get_bool(payload, payload_len, "state", &target) != AC_RTOS_OK &&
            ac_rtos_json_get_bool(payload, payload_len, "channel1", &target) != AC_RTOS_OK) {
            snprintf(reply, sizeof(reply), "{\"success\":false,\"error\":\"missing_state\"}");
        } else {
            if (s_cfg.apply_relay_cb == NULL || s_cfg.apply_relay_cb(1U, target)) {
                s_relay1_state = target;
            }
            snprintf(reply, sizeof(reply),
                     "{\"success\":true,\"channel1\":%s}",
                     s_relay1_state ? "true" : "false");

            /* Also confirm new state on client attributes */
            char client_topic[AC_RTOS_MAX_TOPIC_LEN];
            char confirm[64];
            if (ac_rtos_topic_client_attrs(s_token, client_topic, sizeof(client_topic)) == AC_RTOS_OK) {
                snprintf(confirm, sizeof(confirm), "{\"channel1\":%s}",
                         s_relay1_state ? "true" : "false");
                (void)prv_publish_json(client_topic, confirm);
            }
        }
    } else if (strcmp(method, "getStatus") == 0 || strcmp(method, "get_status") == 0) {
        snprintf(reply, sizeof(reply),
                 "{\"success\":true,\"channel1\":%s,\"setpoint_c\":%.2f,\"uptime_ms\":%lu}",
                 s_relay1_state ? "true" : "false",
                 s_setpoint_c,
                 (unsigned long)prv_get_time_ms());
    } else if (strcmp(method, "reboot") == 0) {
        snprintf(reply, sizeof(reply), "{\"success\":true,\"status\":\"rebooting\"}");
        (void)ac_rtos_rpc_dedup_record(&s_rpc_dedup, req_id, req_id_len, reply);
        (void)prv_publish_json(resp_topic, reply);
        if (s_cfg.request_reboot_cb != NULL) {
            s_cfg.request_reboot_cb(1500U);
        }
        return;
    } else {
        snprintf(reply, sizeof(reply), "{\"success\":false,\"error\":\"unknown_method\"}");
    }

    (void)ac_rtos_rpc_dedup_record(&s_rpc_dedup, req_id, req_id_len, reply);
    (void)prv_publish_json(resp_topic, reply);
}

static void prv_mqtt_event_cb(MQTTContext_t *pMqttContext,
                              MQTTPacketInfo_t *pPacketInfo,
                              MQTTDeserializedInfo_t *pDeserializedInfo)
{
    (void)pMqttContext;
    if ((pPacketInfo->type & 0xF0U) != MQTT_PACKET_TYPE_PUBLISH ||
        pDeserializedInfo == NULL || pDeserializedInfo->pPublishInfo == NULL) {
        return;
    }

    const MQTTPublishInfo_t *pub = pDeserializedInfo->pPublishInfo;
    const char *req_id = NULL;
    size_t req_id_len = 0U;
    ac_rtos_topic_kind_t kind = ac_rtos_classify_topic(
        s_token, pub->pTopicName, pub->topicNameLength, &req_id, &req_id_len);

    if (kind == AC_TOPIC_SHARED_ATTRS || kind == AC_TOPIC_SHARED_RESPONSE) {
        prv_handle_shared_attributes((const char *)pub->pPayload, pub->payloadLength);
    } else if (kind == AC_TOPIC_RPC_REQUEST && req_id != NULL) {
        prv_handle_rpc_request(req_id, req_id_len,
                               (const char *)pub->pPayload, pub->payloadLength);
    }
}

static bool prv_connect_and_subscribe(void)
{
    const char *host = (s_cfg.mqtt_host != NULL) ? s_cfg.mqtt_host : AC_RTOS_DEFAULT_MQTT_HOST;
    uint16_t port = (s_cfg.mqtt_port != 0U) ? s_cfg.mqtt_port : AC_RTOS_DEFAULT_MQTTS_PORT;

    if (s_cfg.tls_connect_cb == NULL ||
        s_cfg.tls_connect_cb(s_cfg.net_ctx, host, port,
                             AC_ISRG_ROOTS_PEM, sizeof(AC_ISRG_ROOTS_PEM)) != 0) {
        return false;
    }

    TransportInterface_t transport;
    transport.pNetworkContext = (NetworkContext_t *)s_cfg.net_ctx;
    transport.recv = prv_transport_recv;
    transport.send = prv_transport_send;
    transport.writev = NULL;

    MQTTFixedBuffer_t fixed_buf;
    fixed_buf.pBuffer = s_mqtt_buf;
    fixed_buf.size = sizeof(s_mqtt_buf);

    if (MQTT_Init(&s_mqtt_ctx, &transport, prv_get_time_ms,
                  prv_mqtt_event_cb, &fixed_buf) != MQTTSuccess) {
        s_cfg.tls_disconnect_cb(s_cfg.net_ctx);
        return false;
    }

    MQTTConnectInfo_t conn;
    memset(&conn, 0, sizeof(conn));
    conn.cleanSession = true;
    conn.keepAliveSeconds = AC_KEEPALIVE_SECONDS;
    conn.pClientIdentifier = s_token;
    conn.clientIdentifierLength = (uint16_t)strlen(s_token);
    conn.pUserName = s_token;
    conn.userNameLength = (uint16_t)strlen(s_token);

    bool session_present = false;
    if (MQTT_Connect(&s_mqtt_ctx, &conn, NULL, 5000U, &session_present) != MQTTSuccess) {
        s_cfg.tls_disconnect_cb(s_cfg.net_ctx);
        return false;
    }

    char sub_shared[AC_RTOS_MAX_TOPIC_LEN];
    char sub_shared_resp[AC_RTOS_MAX_TOPIC_LEN];
    char sub_rpc[AC_RTOS_MAX_TOPIC_LEN];
    (void)ac_rtos_topic_shared_attrs(s_token, sub_shared, sizeof(sub_shared));
    (void)ac_rtos_topic_shared_response(s_token, sub_shared_resp, sizeof(sub_shared_resp));
    (void)ac_rtos_topic_rpc_sub(s_token, sub_rpc, sizeof(sub_rpc));

    MQTTSubscribeInfo_t subs[3];
    memset(subs, 0, sizeof(subs));
    subs[0].qos = MQTTQoS1;
    subs[0].pTopicFilter = sub_shared;
    subs[0].topicFilterLength = (uint16_t)strlen(sub_shared);

    subs[1].qos = MQTTQoS1;
    subs[1].pTopicFilter = sub_shared_resp;
    subs[1].topicFilterLength = (uint16_t)strlen(sub_shared_resp);

    subs[2].qos = MQTTQoS1;
    subs[2].pTopicFilter = sub_rpc;
    subs[2].topicFilterLength = (uint16_t)strlen(sub_rpc);

    if (MQTT_Subscribe(&s_mqtt_ctx, subs, 3U, MQTT_GetPacketId(&s_mqtt_ctx)) != MQTTSuccess) {
        (void)MQTT_Disconnect(&s_mqtt_ctx);
        s_cfg.tls_disconnect_cb(s_cfg.net_ctx);
        return false;
    }

    /* Announce firmware / RTOS health diagnostics on client attributes */
    char client_topic[AC_RTOS_MAX_TOPIC_LEN];
    if (ac_rtos_topic_client_attrs(s_token, client_topic, sizeof(client_topic)) == AC_RTOS_OK) {
        (void)prv_publish_json(client_topic,
                               "{\"rtos\":\"FreeRTOS\",\"sdkCore\":\"" AC_RTOS_CORE_VERSION "\"}");
    }
    return true;
}

static void prv_autoconnecto_task(void *arg)
{
    (void)arg;
    ac_rtos_rpc_dedup_init(&s_rpc_dedup);

    if (s_cfg.read_secure_token_cb != NULL) {
        (void)s_cfg.read_secure_token_cb(s_token, sizeof(s_token));
    } else if (s_cfg.device_token != NULL) {
        strncpy(s_token, s_cfg.device_token, sizeof(s_token) - 1U);
        s_token[sizeof(s_token) - 1U] = '\0';
    }

    char tel_topic[AC_RTOS_MAX_TOPIC_LEN];
    (void)ac_rtos_topic_telemetry(s_token, tel_topic, sizeof(tel_topic));

    uint32_t backoff_ms = 2000U;

    for (;;) {
        if (s_cfg.feed_watchdog_cb != NULL) {
            s_cfg.feed_watchdog_cb();
        }

        if (!prv_connect_and_subscribe()) {
            vTaskDelay(pdMS_TO_TICKS(backoff_ms));
            if (backoff_ms < 30000U) {
                backoff_ms *= 2U;
            }
            continue;
        }
        backoff_ms = 2000U;

        /* Connected steady-state loop */
        for (;;) {
            if (s_cfg.feed_watchdog_cb != NULL) {
                s_cfg.feed_watchdog_cb();
            }

            if (MQTT_ProcessLoop(&s_mqtt_ctx) != MQTTSuccess) {
                if (s_cfg.tls_disconnect_cb != NULL) {
                    s_cfg.tls_disconnect_cb(s_cfg.net_ctx);
                }
                break;
            }

            ac_telemetry_sample_t sample;
            while (xQueueReceive(s_tel_queue, &sample, 0U) == pdTRUE) {
                char payload[224];
                int n = snprintf(
                    payload, sizeof(payload),
                    "{\"temperature\":%.2f,\"humidity\":%.2f,\"voltage1\":%.2f,"
                    "\"current\":%.2f,\"power\":%.3f}",
                    sample.temperature_c,
                    sample.humidity_pct,
                    sample.voltage_v,
                    sample.current_a,
                    sample.active_power_kw);
                if (n > 0 && (size_t)n < sizeof(payload)) {
                    (void)prv_publish_json(tel_topic, payload);
                }
            }

            vTaskDelay(pdMS_TO_TICKS(AC_PROCESS_LOOP_SLICE_MS));
        }
    }
}

bool ac_freertos_start_task(const ac_freertos_config_t *cfg,
                            uint16_t stack_words,
                            uint32_t task_priority)
{
    if (cfg == NULL) {
        return false;
    }
    s_cfg = *cfg;
    if (s_tel_queue == NULL) {
        s_tel_queue = xQueueCreate(AC_TELEMETRY_QUEUE_DEPTH, sizeof(ac_telemetry_sample_t));
        if (s_tel_queue == NULL) {
            return false;
        }
    }
    BaseType_t ok = xTaskCreate(prv_autoconnecto_task,
                                "ac_mqtt",
                                (stack_words >= 1024U) ? stack_words : 2048U,
                                NULL,
                                (UBaseType_t)task_priority,
                                NULL);
    return (ok == pdPASS);
}

bool ac_freertos_enqueue_telemetry(const ac_telemetry_sample_t *sample,
                                   uint32_t wait_ms)
{
    if (s_tel_queue == NULL || sample == NULL) {
        return false;
    }
    return (xQueueSend(s_tel_queue, sample, pdMS_TO_TICKS(wait_ms)) == pdPASS);
}

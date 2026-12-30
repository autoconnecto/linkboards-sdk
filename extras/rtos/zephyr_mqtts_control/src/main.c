/**
 * Zephyr RTOS MQTTS (:8883) Telemetry, Shared Attributes & RPC Example
 *
 * Targets: Nordic nRF9160 / nRF9151 (LTE-M / NB-IoT), nRF7002 DK / nRF52840,
 *          STM32 Nucleo Ethernet (nucleo_h743zi / nucleo_f429zi), native_sim.
 *
 * Implements the full Autoconnecto device contract using Zephyr's native
 * net/mqtt.h + tls_credentials.h and the zero-malloc autoconnecto_rtos.c core:
 *   1. MQTTS (:8883) with ISRG Root X1+X2 CA verification + SNI
 *   2. Periodic telemetry on devices/{token}/telemetry
 *   3. Retained Shared Attribute restore + hardware confirmation on
 *      devices/{token}/attributes/client
 *   4. QoS 1 deduplicated RPC handling on devices/{token}/rpc/request/+
 *
 * Code review + static only — not board-verified.
 */
#include <errno.h>
#include <stdio.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/mqtt.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/tls_credentials.h>

#include "autoconnecto_isrg_roots_c.h"
#include "autoconnecto_rtos.h"

LOG_MODULE_REGISTER(ac_zephyr, LOG_LEVEL_INF);

#ifndef CONFIG_AC_DEVICE_TOKEN
#define CONFIG_AC_DEVICE_TOKEN "REPLACE_WITH_DEVICE_TOKEN"
#endif

#ifndef CONFIG_AC_MQTT_HOST
#define CONFIG_AC_MQTT_HOST AC_RTOS_DEFAULT_MQTT_HOST
#endif

#ifndef CONFIG_AC_TELEMETRY_INTERVAL_SEC
#define CONFIG_AC_TELEMETRY_INTERVAL_SEC 30
#endif

#define AC_CA_CERT_TAG  4201
#define AC_RX_BUF_SIZE  2048
#define AC_TX_BUF_SIZE  2048
#define AC_PAYLOAD_MAX  512

static uint8_t s_rx_buffer[AC_RX_BUF_SIZE];
static uint8_t s_tx_buffer[AC_TX_BUF_SIZE];
static uint8_t s_payload_buf[AC_PAYLOAD_MAX];
static struct mqtt_client s_client;
static struct sockaddr_storage s_broker;
static sec_tag_t s_sec_tags[] = { AC_CA_CERT_TAG };

static ac_rtos_rpc_dedup_t s_rpc_dedup;
static volatile bool s_connected = false;
static bool s_channel1 = false;
static double s_setpoint_c = 24.0;
static uint16_t s_next_msg_id = 1U;

static int ac_publish_qos1(struct mqtt_client *client,
                           const char *topic,
                           const char *json)
{
    struct mqtt_publish_param param;
    memset(&param, 0, sizeof(param));
    param.message.topic.qos = MQTT_QOS_1_AT_LEAST_ONCE;
    param.message.topic.topic.utf8 = (uint8_t *)topic;
    param.message.topic.topic.size = strlen(topic);
    param.message.payload.data = (uint8_t *)json;
    param.message.payload.len = strlen(json);
    param.message_id = s_next_msg_id++;
    if (s_next_msg_id == 0U) {
        s_next_msg_id = 1U;
    }
    param.dup_flag = 0U;
    param.retain_flag = 0U;
    return mqtt_publish(client, &param);
}

static void ac_apply_shared_and_confirm(struct mqtt_client *client,
                                        const char *json,
                                        size_t len)
{
    bool changed = false;
    bool ch1 = false;
    double sp = 0.0;

    if (ac_rtos_json_get_bool(json, len, "channel1", &ch1) == AC_RTOS_OK) {
        s_channel1 = ch1;
        changed = true;
        LOG_INF("Applied shared attr channel1=%s", s_channel1 ? "true" : "false");
    }
    if (ac_rtos_json_get_double(json, len, "setpoint_c", &sp) == AC_RTOS_OK) {
        s_setpoint_c = sp;
        changed = true;
        LOG_INF("Applied shared attr setpoint_c=%.2f", s_setpoint_c);
    }

    if (changed) {
        char topic[AC_RTOS_MAX_TOPIC_LEN];
        char body[160];
        if (ac_rtos_topic_client_attrs(CONFIG_AC_DEVICE_TOKEN, topic, sizeof(topic)) == AC_RTOS_OK) {
            snprintf(body, sizeof(body),
                     "{\"channel1\":%s,\"setpoint_c\":%.2f}",
                     s_channel1 ? "true" : "false", s_setpoint_c);
            (void)ac_publish_qos1(client, topic, body);
        }
    }
}

static void ac_handle_rpc(struct mqtt_client *client,
                          const char *req_id,
                          size_t req_id_len,
                          const char *json,
                          size_t len)
{
    char resp_topic[AC_RTOS_MAX_TOPIC_LEN];
    if (ac_rtos_topic_rpc_response(CONFIG_AC_DEVICE_TOKEN, req_id, req_id_len,
                                   resp_topic, sizeof(resp_topic)) != AC_RTOS_OK) {
        return;
    }

    const char *cached = ac_rtos_rpc_dedup_find(&s_rpc_dedup, req_id, req_id_len);
    if (cached != NULL) {
        (void)ac_publish_qos1(client, resp_topic, cached);
        return;
    }

    char method[48];
    char reply[AC_RTOS_RPC_RESP_MAX_LEN];
    if (ac_rtos_json_get_string(json, len, "method", method, sizeof(method)) != AC_RTOS_OK) {
        snprintf(reply, sizeof(reply), "{\"success\":false,\"error\":\"missing_method\"}");
    } else if (strcmp(method, "set_channel_state") == 0 || strcmp(method, "relay_set") == 0) {
        bool next_state = false;
        if (ac_rtos_json_get_bool(json, len, "state", &next_state) == AC_RTOS_OK ||
            ac_rtos_json_get_bool(json, len, "channel1", &next_state) == AC_RTOS_OK) {
            s_channel1 = next_state;
            snprintf(reply, sizeof(reply), "{\"success\":true,\"channel1\":%s}",
                     s_channel1 ? "true" : "false");

            char client_topic[AC_RTOS_MAX_TOPIC_LEN];
            char confirm[64];
            if (ac_rtos_topic_client_attrs(CONFIG_AC_DEVICE_TOKEN, client_topic, sizeof(client_topic)) == AC_RTOS_OK) {
                snprintf(confirm, sizeof(confirm), "{\"channel1\":%s}",
                         s_channel1 ? "true" : "false");
                (void)ac_publish_qos1(client, client_topic, confirm);
            }
        } else {
            snprintf(reply, sizeof(reply), "{\"success\":false,\"error\":\"missing_state\"}");
        }
    } else if (strcmp(method, "getStatus") == 0 || strcmp(method, "get_status") == 0) {
        snprintf(reply, sizeof(reply),
                 "{\"success\":true,\"rtos\":\"Zephyr\",\"channel1\":%s,\"uptime_s\":%lld}",
                 s_channel1 ? "true" : "false",
                 (long long)(k_uptime_get() / 1000));
    } else {
        snprintf(reply, sizeof(reply), "{\"success\":false,\"error\":\"unknown_method\"}");
    }

    (void)ac_rtos_rpc_dedup_record(&s_rpc_dedup, req_id, req_id_len, reply);
    (void)ac_publish_qos1(client, resp_topic, reply);
}

static void ac_subscribe_control_topics(struct mqtt_client *client)
{
    static char s_sub_shared[AC_RTOS_MAX_TOPIC_LEN];
    static char s_sub_resp[AC_RTOS_MAX_TOPIC_LEN];
    static char s_sub_rpc[AC_RTOS_MAX_TOPIC_LEN];

    (void)ac_rtos_topic_shared_attrs(CONFIG_AC_DEVICE_TOKEN, s_sub_shared, sizeof(s_sub_shared));
    (void)ac_rtos_topic_shared_response(CONFIG_AC_DEVICE_TOKEN, s_sub_resp, sizeof(s_sub_resp));
    (void)ac_rtos_topic_rpc_sub(CONFIG_AC_DEVICE_TOKEN, s_sub_rpc, sizeof(s_sub_rpc));

    struct mqtt_topic topics[3] = {
        { .topic = { .utf8 = (uint8_t *)s_sub_shared, .size = strlen(s_sub_shared) }, .qos = MQTT_QOS_1_AT_LEAST_ONCE },
        { .topic = { .utf8 = (uint8_t *)s_sub_resp,   .size = strlen(s_sub_resp)   }, .qos = MQTT_QOS_1_AT_LEAST_ONCE },
        { .topic = { .utf8 = (uint8_t *)s_sub_rpc,    .size = strlen(s_sub_rpc)    }, .qos = MQTT_QOS_1_AT_LEAST_ONCE },
    };
    struct mqtt_subscription_list list = {
        .list = topics,
        .list_count = 3U,
        .message_id = s_next_msg_id++,
    };
    (void)mqtt_subscribe(client, &list);
}

static void mqtt_evt_handler(struct mqtt_client *const client,
                             const struct mqtt_evt *evt)
{
    switch (evt->type) {
    case MQTT_EVT_CONNACK:
        if (evt->result == 0) {
            s_connected = true;
            LOG_INF("Autoconnecto MQTTS connected");
            ac_subscribe_control_topics(client);
        } else {
            LOG_ERR("CONNACK rejected: %d", evt->result);
        }
        break;

    case MQTT_EVT_DISCONNECT:
        s_connected = false;
        LOG_WRN("MQTTS disconnected (%d)", evt->result);
        break;

    case MQTT_EVT_PUBLISH: {
        const struct mqtt_publish_param *p = &evt->param.publish;
        size_t len = p->message.payload.len;
        if (len >= sizeof(s_payload_buf)) {
            len = sizeof(s_payload_buf) - 1U;
        }
        int rd = mqtt_readall_publish_payload(client, s_payload_buf, len);
        if (p->message.topic.qos == MQTT_QOS_1_AT_LEAST_ONCE) {
            struct mqtt_puback_param ack = { .message_id = p->message_id };
            (void)mqtt_publish_qos1_ack(client, &ack);
        }
        if (rd >= 0) {
            s_payload_buf[len] = '\0';
            const char *req_id = NULL;
            size_t req_id_len = 0U;
            ac_rtos_topic_kind_t kind = ac_rtos_classify_topic(
                CONFIG_AC_DEVICE_TOKEN,
                (const char *)p->message.topic.topic.utf8,
                p->message.topic.topic.size,
                &req_id, &req_id_len);
            if (kind == AC_TOPIC_SHARED_ATTRS || kind == AC_TOPIC_SHARED_RESPONSE) {
                ac_apply_shared_and_confirm(client, (const char *)s_payload_buf, len);
            } else if (kind == AC_TOPIC_RPC_REQUEST && req_id != NULL) {
                ac_handle_rpc(client, req_id, req_id_len, (const char *)s_payload_buf, len);
            }
        }
        break;
    }

    default:
        break;
    }
}

static int resolve_broker(void)
{
    struct zsock_addrinfo hints;
    struct zsock_addrinfo *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;

    int err = zsock_getaddrinfo(CONFIG_AC_MQTT_HOST, "8883", &hints, &res);
    if (err != 0 || res == NULL) {
        LOG_ERR("DNS lookup failed for %s: %d", CONFIG_AC_MQTT_HOST, err);
        return -EIO;
    }
    memcpy(&s_broker, res->ai_addr, res->ai_addrlen);
    zsock_freeaddrinfo(res);
    return 0;
}

int main(void)
{
    ac_rtos_rpc_dedup_init(&s_rpc_dedup);

    int rc = tls_credential_add(AC_CA_CERT_TAG,
                                TLS_CREDENTIAL_CA_CERTIFICATE,
                                AC_ISRG_ROOTS_PEM,
                                sizeof(AC_ISRG_ROOTS_PEM));
    if (rc < 0 && rc != -EEXIST) {
        LOG_ERR("tls_credential_add failed: %d", rc);
        return rc;
    }

    char tel_topic[AC_RTOS_MAX_TOPIC_LEN];
    (void)ac_rtos_topic_telemetry(CONFIG_AC_DEVICE_TOKEN, tel_topic, sizeof(tel_topic));

    struct mqtt_utf8 user_utf8 = {
        .utf8 = (const uint8_t *)CONFIG_AC_DEVICE_TOKEN,
        .size = strlen(CONFIG_AC_DEVICE_TOKEN),
    };

    for (;;) {
        if (resolve_broker() != 0) {
            k_sleep(K_SECONDS(5));
            continue;
        }

        mqtt_client_init(&s_client);
        s_client.broker = &s_broker;
        s_client.evt_cb = mqtt_evt_handler;
        s_client.client_id = user_utf8;
        s_client.user_name = &user_utf8;
        s_client.password = NULL;
        s_client.protocol_version = MQTT_VERSION_3_1_1;
        s_client.rx_buf = s_rx_buffer;
        s_client.rx_buf_size = sizeof(s_rx_buffer);
        s_client.tx_buf = s_tx_buffer;
        s_client.tx_buf_size = sizeof(s_tx_buffer);
        s_client.keepalive = 60U;

        s_client.transport.type = MQTT_TRANSPORT_SECURE;
        struct mqtt_sec_config *tls_cfg = &s_client.transport.tls.config;
        tls_cfg->peer_verify = TLS_PEER_VERIFY_REQUIRED;
        tls_cfg->cipher_list = NULL;
        tls_cfg->sec_tag_list = s_sec_tags;
        tls_cfg->sec_tag_count = ARRAY_SIZE(s_sec_tags);
        tls_cfg->hostname = CONFIG_AC_MQTT_HOST;

        rc = mqtt_connect(&s_client);
        if (rc != 0) {
            LOG_WRN("mqtt_connect failed (%d) — retrying in 5s", rc);
            k_sleep(K_SECONDS(5));
            continue;
        }

        int64_t next_tel_ms = k_uptime_get();
        while (s_connected || rc == 0) {
            struct zsock_pollfd fds[1];
            fds[0].fd = s_client.transport.tls.sock;
            fds[0].events = ZSOCK_POLLIN;

            int poll_rc = zsock_poll(fds, 1, 1000);
            if (poll_rc > 0 && (fds[0].revents & ZSOCK_POLLIN)) {
                if (mqtt_input(&s_client) != 0) {
                    break;
                }
            }
            if (mqtt_live(&s_client) != 0 && errno != EAGAIN) {
                /* keepalive due or error */
            }
            if (!s_connected && poll_rc == 0) {
                /* waiting for CONNACK or disconnected */
            }

            if (s_connected && k_uptime_get() >= next_tel_ms) {
                char payload[192];
                snprintf(payload, sizeof(payload),
                         "{\"temperature\":24.6,\"humidity\":52.0,\"voltage1\":231.4,"
                         "\"current\":3.8,\"power\":879.3}");
                (void)ac_publish_qos1(&s_client, tel_topic, payload);
                next_tel_ms = k_uptime_get() + (CONFIG_AC_TELEMETRY_INTERVAL_SEC * 1000LL);
            }
        }

        (void)mqtt_abort(&s_client);
        s_connected = false;
        k_sleep(K_SECONDS(5));
    }
}

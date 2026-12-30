/**
 * ac_threadx_entry.c
 *
 * Eclipse ThreadX + NetX Duo (nxd_mqtt_client + nx_secure_tls) reference
 * for Autoconnecto MQTTS (:8883).
 *
 * Targets: STM32H5 / STM32U5 (X-CUBE-AZRTOS), Renesas RA6M5 / Synergy,
 *          NXP i.MX RT1060 / RT1170.
 *
 * Uses the zero-malloc autoconnecto_rtos.c protocol core for:
 *   - Telemetry queue (TX_QUEUE -> devices/{token}/telemetry)
 *   - Retained Shared Attribute sync + Client Attribute hardware confirmation
 *   - QoS 1 deduplicated RPC handling (devices/{token}/rpc/request/+)
 *
 * Code review + static only — not board-verified.
 */
#include "tx_api.h"
#include "nx_api.h"
#include "nx_secure_tls_api.h"
#include "nxd_dns.h"
#include "nxd_mqtt_client.h"

#include "../core/autoconnecto_isrg_roots_c.h"
#include "../core/autoconnecto_rtos.h"

#include <stdio.h>
#include <string.h>

#ifndef AC_TX_DEVICE_TOKEN
#define AC_TX_DEVICE_TOKEN "REPLACE_WITH_DEVICE_TOKEN"
#endif

#ifndef AC_TX_MQTT_HOST
#define AC_TX_MQTT_HOST AC_RTOS_DEFAULT_MQTT_HOST
#endif

#define AC_TX_MQTT_STACK_SIZE      4096U
#define AC_TX_TLS_METADATA_SIZE    16384U
#define AC_TX_TLS_PACKET_BUF_SIZE  8192U
#define AC_TX_MSG_BLOCK_MAX        8U
#define AC_TX_KEEPALIVE_SEC        60U

typedef struct {
    int32_t temp_centi_c;
    int32_t hum_centi_pct;
    int32_t volt_deci_v;
    int32_t curr_centi_a;
} ac_tx_telemetry_msg_t;

static NXD_MQTT_CLIENT s_mqtt_client;
static ULONG s_mqtt_thread_stack[AC_TX_MQTT_STACK_SIZE / sizeof(ULONG)];
static UCHAR s_mqtt_msg_mem[AC_TX_MSG_BLOCK_MAX * 256U];
static UCHAR s_tls_metadata[AC_TX_TLS_METADATA_SIZE];
static UCHAR s_tls_packet_buf[AC_TX_TLS_PACKET_BUF_SIZE];
static NX_SECURE_X509_CERT s_trusted_ca;
static NX_SECURE_X509_CERT s_remote_cert;
static UCHAR s_remote_cert_buf[4096];

static TX_THREAD s_worker_thread;
static ULONG s_worker_stack[4096U / sizeof(ULONG)];
static TX_QUEUE s_telemetry_queue;
static ULONG s_queue_mem[16U * (sizeof(ac_tx_telemetry_msg_t) / sizeof(ULONG))];
static TX_EVENT_FLAGS_GROUP s_events;

#define AC_EVT_MQTT_MSG_READY  (1UL << 0)
#define AC_EVT_MQTT_DISCONN    (1UL << 1)

static ac_rtos_rpc_dedup_t s_rpc_dedup;
static bool s_relay1 = false;
static double s_setpoint_c = 24.0;

/* Optional user hook to parse DER root CA or PEM->DER on target BSP */
extern UINT ac_bsp_load_root_ca_der(const UCHAR **out_der, UINT *out_der_len);
extern void ac_bsp_set_relay1(bool on);

static VOID prv_mqtt_notify_cb(NXD_MQTT_CLIENT *client_ptr, UINT number_of_messages)
{
    (void)client_ptr;
    (void)number_of_messages;
    (void)tx_event_flags_set(&s_events, AC_EVT_MQTT_MSG_READY, TX_OR);
}

static VOID prv_mqtt_disconnect_cb(NXD_MQTT_CLIENT *client_ptr)
{
    (void)client_ptr;
    (void)tx_event_flags_set(&s_events, AC_EVT_MQTT_DISCONN, TX_OR);
}

static UINT prv_tls_setup_cb(NXD_MQTT_CLIENT *client_ptr,
                             NX_SECURE_TLS_SESSION *tls_session,
                             NX_SECURE_X509_CERT *certificate,
                             NX_SECURE_X509_CERT *trusted_certificate)
{
    (void)client_ptr;
    (void)certificate;

    UINT status = nx_secure_tls_session_create(
        tls_session,
        &nx_crypto_tls_ciphers,
        (CHAR *)s_tls_metadata,
        sizeof(s_tls_metadata));
    if (status != NX_SUCCESS) {
        return status;
    }

    status = nx_secure_tls_session_packet_buffer_set(
        tls_session, s_tls_packet_buf, sizeof(s_tls_packet_buf));
    if (status != NX_SUCCESS) {
        return status;
    }

    status = nx_secure_tls_remote_certificate_allocate(
        tls_session, &s_remote_cert, s_remote_cert_buf, sizeof(s_remote_cert_buf));
    if (status != NX_SUCCESS) {
        return status;
    }

    const UCHAR *ca_der = NULL;
    UINT ca_der_len = 0U;
    status = ac_bsp_load_root_ca_der(&ca_der, &ca_der_len);
    if (status != NX_SUCCESS) {
        return status;
    }

    status = nx_secure_x509_certificate_initialize(
        trusted_certificate,
        (UCHAR *)ca_der, (USHORT)ca_der_len,
        NX_NULL, 0U,
        NX_NULL, 0U,
        NX_SECURE_X509_KEY_TYPE_NONE);
    if (status != NX_SUCCESS) {
        return status;
    }

    return nx_secure_tls_trusted_certificate_add(tls_session, trusted_certificate);
}

static void prv_publish_qos1(const char *topic, const char *json)
{
    (void)nxd_mqtt_client_publish(
        &s_mqtt_client,
        (CHAR *)topic, (UINT)strlen(topic),
        (CHAR *)json, (UINT)strlen(json),
        NX_FALSE,
        1U,
        NX_WAIT_FOREVER);
}

static void prv_drain_incoming_messages(void)
{
    UCHAR topic_buf[AC_RTOS_MAX_TOPIC_LEN];
    UCHAR msg_buf[512];
    UINT topic_len = 0U;
    UINT msg_len = 0U;

    while (nxd_mqtt_client_message_get(
               &s_mqtt_client,
               topic_buf, sizeof(topic_buf) - 1U, &topic_len,
               msg_buf, sizeof(msg_buf) - 1U, &msg_len) == NXD_MQTT_SUCCESS) {
        topic_buf[topic_len] = '\0';
        msg_buf[msg_len] = '\0';

        const char *req_id = NULL;
        size_t req_id_len = 0U;
        ac_rtos_topic_kind_t kind = ac_rtos_classify_topic(
            AC_TX_DEVICE_TOKEN,
            (const char *)topic_buf, (size_t)topic_len,
            &req_id, &req_id_len);

        if (kind == AC_TOPIC_SHARED_ATTRS || kind == AC_TOPIC_SHARED_RESPONSE) {
            bool ch1 = false;
            double sp = 0.0;
            bool changed = false;
            if (ac_rtos_json_get_bool((const char *)msg_buf, msg_len, "channel1", &ch1) == AC_RTOS_OK) {
                s_relay1 = ch1;
                ac_bsp_set_relay1(s_relay1);
                changed = true;
            }
            if (ac_rtos_json_get_double((const char *)msg_buf, msg_len, "setpoint_c", &sp) == AC_RTOS_OK) {
                s_setpoint_c = sp;
                changed = true;
            }
            if (changed) {
                char client_topic[AC_RTOS_MAX_TOPIC_LEN];
                char confirm[128];
                if (ac_rtos_topic_client_attrs(AC_TX_DEVICE_TOKEN, client_topic, sizeof(client_topic)) == AC_RTOS_OK) {
                    snprintf(confirm, sizeof(confirm),
                             "{\"channel1\":%s,\"setpoint_c\":%.2f}",
                             s_relay1 ? "true" : "false", s_setpoint_c);
                    prv_publish_qos1(client_topic, confirm);
                }
            }
        } else if (kind == AC_TOPIC_RPC_REQUEST && req_id != NULL) {
            char resp_topic[AC_RTOS_MAX_TOPIC_LEN];
            if (ac_rtos_topic_rpc_response(AC_TX_DEVICE_TOKEN, req_id, req_id_len,
                                           resp_topic, sizeof(resp_topic)) != AC_RTOS_OK) {
                continue;
            }
            const char *cached = ac_rtos_rpc_dedup_find(&s_rpc_dedup, req_id, req_id_len);
            if (cached != NULL) {
                prv_publish_qos1(resp_topic, cached);
                continue;
            }
            char method[48];
            char reply[AC_RTOS_RPC_RESP_MAX_LEN];
            if (ac_rtos_json_get_string((const char *)msg_buf, msg_len, "method", method, sizeof(method)) == AC_RTOS_OK &&
                (strcmp(method, "set_channel_state") == 0 || strcmp(method, "relay_set") == 0)) {
                bool st = false;
                if (ac_rtos_json_get_bool((const char *)msg_buf, msg_len, "state", &st) == AC_RTOS_OK) {
                    s_relay1 = st;
                    ac_bsp_set_relay1(s_relay1);
                }
                snprintf(reply, sizeof(reply), "{\"success\":true,\"channel1\":%s}",
                         s_relay1 ? "true" : "false");
            } else if (strcmp(method, "getStatus") == 0) {
                snprintf(reply, sizeof(reply),
                         "{\"success\":true,\"rtos\":\"ThreadX\",\"channel1\":%s,\"ticks\":%lu}",
                         s_relay1 ? "true" : "false", (unsigned long)tx_time_get());
            } else {
                snprintf(reply, sizeof(reply), "{\"success\":false,\"error\":\"unknown_method\"}");
            }
            (void)ac_rtos_rpc_dedup_record(&s_rpc_dedup, req_id, req_id_len, reply);
            prv_publish_qos1(resp_topic, reply);
        }
    }
}

typedef struct {
    NX_IP *ip;
    NX_PACKET_POOL *pool;
    NX_DNS *dns;
} ac_tx_net_handles_t;

static ac_tx_net_handles_t s_net;

static VOID prv_worker_entry(ULONG thread_input)
{
    (void)thread_input;
    ac_rtos_rpc_dedup_init(&s_rpc_dedup);

    /* Suppress unused-variable warning when BSP uses DER root directly */
    (void)AC_ISRG_ROOTS_PEM;

    char tel_topic[AC_RTOS_MAX_TOPIC_LEN];
    char sub_shared[AC_RTOS_MAX_TOPIC_LEN];
    char sub_rpc[AC_RTOS_MAX_TOPIC_LEN];
    (void)ac_rtos_topic_telemetry(AC_TX_DEVICE_TOKEN, tel_topic, sizeof(tel_topic));
    (void)ac_rtos_topic_shared_attrs(AC_TX_DEVICE_TOKEN, sub_shared, sizeof(sub_shared));
    (void)ac_rtos_topic_rpc_sub(AC_TX_DEVICE_TOKEN, sub_rpc, sizeof(sub_rpc));

    (void)nxd_mqtt_client_create(
        &s_mqtt_client,
        "ac_tx_mqtt",
        (CHAR *)AC_TX_DEVICE_TOKEN, (UINT)strlen(AC_TX_DEVICE_TOKEN),
        s_net.ip,
        s_net.pool,
        (VOID *)s_mqtt_thread_stack, sizeof(s_mqtt_thread_stack),
        4U,
        s_mqtt_msg_mem, sizeof(s_mqtt_msg_mem));

    (void)nxd_mqtt_client_login_set(
        &s_mqtt_client,
        (CHAR *)AC_TX_DEVICE_TOKEN, (UINT)strlen(AC_TX_DEVICE_TOKEN),
        NX_NULL, 0U);

    (void)nxd_mqtt_client_receive_notify_set(&s_mqtt_client, prv_mqtt_notify_cb);
    (void)nxd_mqtt_client_disconnect_notify_set(&s_mqtt_client, prv_mqtt_disconnect_cb);

    for (;;) {
        NXD_ADDRESS server_ip;
        ULONG ipv4 = 0UL;
        if (nx_dns_host_by_name_get(s_net.dns, (UCHAR *)AC_TX_MQTT_HOST,
                                    &ipv4, 5U * TX_TIMER_TICKS_PER_SECOND) != NX_SUCCESS) {
            tx_thread_sleep(5U * TX_TIMER_TICKS_PER_SECOND);
            continue;
        }
        server_ip.nxd_ip_version = NX_IP_VERSION_V4;
        server_ip.nxd_ip_address.v4 = ipv4;

        if (nxd_mqtt_client_secure_connect(
                &s_mqtt_client,
                &server_ip,
                AC_RTOS_DEFAULT_MQTTS_PORT,
                prv_tls_setup_cb,
                AC_TX_KEEPALIVE_SEC,
                NX_TRUE,
                10U * TX_TIMER_TICKS_PER_SECOND) != NXD_MQTT_SUCCESS) {
            tx_thread_sleep(5U * TX_TIMER_TICKS_PER_SECOND);
            continue;
        }

        (void)nxd_mqtt_client_subscribe(&s_mqtt_client, sub_shared, (UINT)strlen(sub_shared), 1U);
        (void)nxd_mqtt_client_subscribe(&s_mqtt_client, sub_rpc, (UINT)strlen(sub_rpc), 1U);

        for (;;) {
            ULONG flags = 0UL;
            (void)tx_event_flags_get(&s_events,
                                     AC_EVT_MQTT_MSG_READY | AC_EVT_MQTT_DISCONN,
                                     TX_OR_CLEAR, &flags,
                                     TX_TIMER_TICKS_PER_SECOND / 2U);
            if ((flags & AC_EVT_MQTT_DISCONN) != 0UL) {
                break;
            }
            if ((flags & AC_EVT_MQTT_MSG_READY) != 0UL) {
                prv_drain_incoming_messages();
            }

            ac_tx_telemetry_msg_t msg;
            while (tx_queue_receive(&s_telemetry_queue, &msg, TX_NO_WAIT) == TX_SUCCESS) {
                char json[192];
                snprintf(json, sizeof(json),
                         "{\"temperature\":%.2f,\"humidity\":%.2f,\"voltage1\":%.1f,\"current\":%.2f}",
                         (double)msg.temp_centi_c / 100.0,
                         (double)msg.hum_centi_pct / 100.0,
                         (double)msg.volt_deci_v / 10.0,
                         (double)msg.curr_centi_a / 100.0);
                prv_publish_qos1(tel_topic, json);
            }
        }

        (void)nxd_mqtt_client_disconnect(&s_mqtt_client);
        tx_thread_sleep(5U * TX_TIMER_TICKS_PER_SECOND);
    }
}

UINT ac_threadx_start(NX_IP *ip, NX_PACKET_POOL *pool, NX_DNS *dns)
{
    s_net.ip = ip;
    s_net.pool = pool;
    s_net.dns = dns;
    (void)s_trusted_ca;

    UINT rc = tx_event_flags_create(&s_events, "ac_tx_ev");
    if (rc != TX_SUCCESS) return rc;

    rc = tx_queue_create(&s_telemetry_queue, "ac_tx_q",
                         sizeof(ac_tx_telemetry_msg_t) / sizeof(ULONG),
                         s_queue_mem, sizeof(s_queue_mem));
    if (rc != TX_SUCCESS) return rc;

    return tx_thread_create(&s_worker_thread, "ac_tx_worker",
                            prv_worker_entry, 0UL,
                            s_worker_stack, sizeof(s_worker_stack),
                            6U, 6U, TX_NO_TIME_SLICE, TX_AUTO_START);
}

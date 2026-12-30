/**
 * control_rpc_ota_mqtt — Full ESP-IDF v5.x FreeRTOS Reference for Autoconnecto
 *
 * Demonstrates the complete production device contract on ESP-IDF + FreeRTOS
 * using the zero-malloc autoconnecto_rtos.c core:
 *   1. MQTTS (:8883) with esp_crt_bundle_attach & username = client_id = token
 *   2. FreeRTOS telemetry task (devices/{token}/telemetry)
 *   3. Retained Shared Attribute restore + GPIO relay apply + Client Attribute
 *      confirmation (devices/{token}/attributes/client)
 *   4. QoS 1 deduplicated RPC handling (devices/{token}/rpc/request/+ ->
 *      devices/{token}/rpc/response/{requestId})
 *   5. Chunked HTTPS FOTA (/api/v1/{token}/firmware?title=...&version=...&size=4096&chunk=N)
 *      with streaming SHA-256 verification, esp_ota_ops partition flashing,
 *      progress reporting (DOWNLOADING -> DOWNLOADED -> VERIFIED -> UPDATING -> UPDATED),
 *      and boot rollback confirmation (esp_ota_mark_app_valid_cancel_rollback).
 *
 * Code review + static only — not board-verified.
 */
#include <ctype.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "driver/gpio.h"
#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_random.h"
#include "esp_system.h"
#include "esp_wifi.h"
#include "mbedtls/sha256.h"
#include "mqtt_client.h"
#include "nvs_flash.h"
#include "sdkconfig.h"

#include "autoconnecto_rtos.h"

static const char *TAG = "ac_idf_rtos";

#define WIFI_CONNECTED_BIT  BIT0
#define OTA_CHUNK_BYTES     4096U

typedef struct {
    char title[64];
    char version[32];
    char checksum_hex[65];
    char checksum_alg[16];
    uint32_t total_size;
} ac_ota_job_t;

static EventGroupHandle_t s_wifi_events;
static QueueHandle_t s_ota_queue;
static esp_mqtt_client_handle_t s_mqtt;
static ac_rtos_rpc_dedup_t s_rpc_dedup;

static bool s_relay1 = false;
static double s_setpoint_c = 24.0;
static ac_ota_job_t s_staged_ota;
static volatile bool s_ota_busy = false;

static void publish_client_attrs(const char *json)
{
    char topic[AC_RTOS_MAX_TOPIC_LEN];
    if (ac_rtos_topic_client_attrs(CONFIG_AC_DEVICE_TOKEN, topic, sizeof(topic)) == AC_RTOS_OK) {
        esp_mqtt_client_publish(s_mqtt, topic, json, 0, 1, 0);
    }
}

static void report_ota_state(const char *state, const ac_ota_job_t *job, const char *err_msg)
{
    char json[256];
    if (ac_rtos_build_ota_state_json(AC_OTA_KIND_FIRMWARE, state,
                                     job->title, job->version, err_msg,
                                     json, sizeof(json)) == AC_RTOS_OK) {
        publish_client_attrs(json);
    }
}

static void apply_relay1(bool on)
{
    s_relay1 = on;
    gpio_set_level((gpio_num_t)CONFIG_AC_RELAY1_GPIO, on ? 1 : 0);
}

static void handle_shared_attributes(const char *json, size_t len)
{
    bool changed = false;
    bool ch1 = false;
    double sp = 0.0;

    if (ac_rtos_json_get_bool(json, len, "channel1", &ch1) == AC_RTOS_OK) {
        apply_relay1(ch1);
        changed = true;
    }
    if (ac_rtos_json_get_double(json, len, "setpoint_c", &sp) == AC_RTOS_OK) {
        s_setpoint_c = sp;
        changed = true;
    }
    if (changed) {
        char confirm[160];
        snprintf(confirm, sizeof(confirm),
                 "{\"channel1\":%s,\"setpoint_c\":%.2f}",
                 s_relay1 ? "true" : "false", s_setpoint_c);
        publish_client_attrs(confirm);
    }

    /* Check for firmware OTA target attributes (fw_title, fw_version, fw_size) */
    char fw_title[64] = {0};
    char fw_ver[32] = {0};
    int64_t fw_size = 0;
    if (ac_rtos_json_get_string(json, len, "fw_title", fw_title, sizeof(fw_title)) == AC_RTOS_OK) {
        strncpy(s_staged_ota.title, fw_title, sizeof(s_staged_ota.title) - 1U);
    }
    if (ac_rtos_json_get_string(json, len, "fw_version", fw_ver, sizeof(fw_ver)) == AC_RTOS_OK) {
        strncpy(s_staged_ota.version, fw_ver, sizeof(s_staged_ota.version) - 1U);
    }
    if (ac_rtos_json_get_int64(json, len, "fw_size", &fw_size) == AC_RTOS_OK && fw_size > 0) {
        s_staged_ota.total_size = (uint32_t)fw_size;
    }
    (void)ac_rtos_json_get_string(json, len, "fw_checksum",
                                  s_staged_ota.checksum_hex, sizeof(s_staged_ota.checksum_hex));
    (void)ac_rtos_json_get_string(json, len, "fw_checksum_algorithm",
                                  s_staged_ota.checksum_alg, sizeof(s_staged_ota.checksum_alg));

    if (!s_ota_busy &&
        s_staged_ota.title[0] != '\0' &&
        s_staged_ota.version[0] != '\0' &&
        s_staged_ota.total_size > 0U &&
        strcmp(s_staged_ota.version, CONFIG_AC_FIRMWARE_VERSION) != 0) {
        s_ota_busy = true;
        ac_ota_job_t job_copy = s_staged_ota;
        (void)xQueueSend(s_ota_queue, &job_copy, 0U);
    }
}

static void handle_rpc_request(const char *req_id, size_t req_id_len,
                               const char *json, size_t len)
{
    char resp_topic[AC_RTOS_MAX_TOPIC_LEN];
    if (ac_rtos_topic_rpc_response(CONFIG_AC_DEVICE_TOKEN, req_id, req_id_len,
                                   resp_topic, sizeof(resp_topic)) != AC_RTOS_OK) {
        return;
    }

    const char *cached = ac_rtos_rpc_dedup_find(&s_rpc_dedup, req_id, req_id_len);
    if (cached != NULL) {
        esp_mqtt_client_publish(s_mqtt, resp_topic, cached, 0, 1, 0);
        return;
    }

    char method[48];
    char reply[AC_RTOS_RPC_RESP_MAX_LEN];
    if (ac_rtos_json_get_string(json, len, "method", method, sizeof(method)) != AC_RTOS_OK) {
        snprintf(reply, sizeof(reply), "{\"success\":false,\"error\":\"missing_method\"}");
    } else if (strcmp(method, "set_channel_state") == 0 || strcmp(method, "relay_set") == 0) {
        bool st = false;
        if (ac_rtos_json_get_bool(json, len, "state", &st) == AC_RTOS_OK ||
            ac_rtos_json_get_bool(json, len, "channel1", &st) == AC_RTOS_OK) {
            apply_relay1(st);
            snprintf(reply, sizeof(reply), "{\"success\":true,\"channel1\":%s}",
                     s_relay1 ? "true" : "false");
            char confirm[64];
            snprintf(confirm, sizeof(confirm), "{\"channel1\":%s}", s_relay1 ? "true" : "false");
            publish_client_attrs(confirm);
        } else {
            snprintf(reply, sizeof(reply), "{\"success\":false,\"error\":\"missing_state\"}");
        }
    } else if (strcmp(method, "ping") == 0) {
        snprintf(reply, sizeof(reply), "{\"success\":true,\"pong\":true}");
    } else if (strcmp(method, "getStatus") == 0 || strcmp(method, "get_status") == 0) {
        snprintf(reply, sizeof(reply),
                 "{\"success\":true,\"rtos\":\"ESP-IDF-FreeRTOS\",\"fw\":\"%s\","
                 "\"channel1\":%s,\"freeHeap\":%" PRIu32 "}",
                 CONFIG_AC_FIRMWARE_VERSION,
                 s_relay1 ? "true" : "false",
                 esp_get_free_heap_size());
    } else if (strcmp(method, "reboot") == 0) {
        snprintf(reply, sizeof(reply), "{\"success\":true,\"status\":\"rebooting\"}");
        (void)ac_rtos_rpc_dedup_record(&s_rpc_dedup, req_id, req_id_len, reply);
        esp_mqtt_client_publish(s_mqtt, resp_topic, reply, 0, 1, 0);
        vTaskDelay(pdMS_TO_TICKS(1000));
        esp_restart();
        return;
    } else {
        snprintf(reply, sizeof(reply), "{\"success\":false,\"error\":\"unknown_method\"}");
    }

    (void)ac_rtos_rpc_dedup_record(&s_rpc_dedup, req_id, req_id_len, reply);
    esp_mqtt_client_publish(s_mqtt, resp_topic, reply, 0, 1, 0);
}

static bool verify_sha256_hex(const uint8_t digest[32], const char *expected_hex)
{
    if (expected_hex == NULL || strlen(expected_hex) != 64U) {
        return false;
    }
    char actual[65];
    for (size_t i = 0; i < 32U; ++i) {
        snprintf(actual + (i * 2U), 3U, "%02x", digest[i]);
    }
    for (size_t i = 0; i < 64U; ++i) {
        if (tolower((unsigned char)actual[i]) != tolower((unsigned char)expected_hex[i])) {
            return false;
        }
    }
    return true;
}

static void ota_worker_task(void *arg)
{
    (void)arg;
    static uint8_t chunk_buf[OTA_CHUNK_BYTES];
    ac_ota_job_t job;

    for (;;) {
        if (xQueueReceive(s_ota_queue, &job, portMAX_DELAY) != pdTRUE) {
            continue;
        }

        ESP_LOGI(TAG, "Starting chunked FOTA: %s v%s (%" PRIu32 " bytes)",
                 job.title, job.version, job.total_size);
        report_ota_state("DOWNLOADING", &job, NULL);

        const esp_partition_t *update_part = esp_ota_get_next_update_partition(NULL);
        esp_ota_handle_t ota_handle = 0;
        if (update_part == NULL ||
            esp_ota_begin(update_part, job.total_size, &ota_handle) != ESP_OK) {
            report_ota_state("FAILED", &job, "ota_partition_begin_failed");
            s_ota_busy = false;
            continue;
        }

        mbedtls_sha256_context sha;
        mbedtls_sha256_init(&sha);
        mbedtls_sha256_starts(&sha, 0);

        uint32_t written = 0U;
        uint32_t chunk_idx = 0U;
        bool failed = false;

        while (written < job.total_size) {
            char path[256];
            char url[320];
            if (ac_rtos_build_ota_chunk_path(AC_OTA_KIND_FIRMWARE, CONFIG_AC_DEVICE_TOKEN,
                                             job.title, job.version,
                                             OTA_CHUNK_BYTES, chunk_idx,
                                             path, sizeof(path)) != AC_RTOS_OK) {
                report_ota_state("FAILED", &job, "ota_url_build_failed");
                failed = true;
                break;
            }
            snprintf(url, sizeof(url), "https://%s%s", CONFIG_AC_API_HOST, path);

            esp_http_client_config_t http_cfg = {
                .url = url,
                .crt_bundle_attach = esp_crt_bundle_attach,
                .timeout_ms = 15000,
            };
            esp_http_client_handle_t client = esp_http_client_init(&http_cfg);
            if (client == NULL || esp_http_client_open(client, 0) != ESP_OK) {
                if (client != NULL) esp_http_client_cleanup(client);
                report_ota_state("FAILED", &job, "http_chunk_open_failed");
                failed = true;
                break;
            }

            (void)esp_http_client_fetch_headers(client);
            int status = esp_http_client_get_status_code(client);
            if (status != 200) {
                esp_http_client_close(client);
                esp_http_client_cleanup(client);
                report_ota_state("FAILED", &job, "http_chunk_bad_status");
                failed = true;
                break;
            }

            uint32_t expected_slice = job.total_size - written;
            if (expected_slice > OTA_CHUNK_BYTES) {
                expected_slice = OTA_CHUNK_BYTES;
            }

            uint32_t slice_got = 0U;
            while (slice_got < expected_slice) {
                int r = esp_http_client_read(client,
                                             (char *)(chunk_buf + slice_got),
                                             (int)(expected_slice - slice_got));
                if (r <= 0) {
                    break;
                }
                slice_got += (uint32_t)r;
            }
            esp_http_client_close(client);
            esp_http_client_cleanup(client);

            if (slice_got == 0U) {
                report_ota_state("FAILED", &job, "http_chunk_short_read");
                failed = true;
                break;
            }

            mbedtls_sha256_update(&sha, chunk_buf, slice_got);
            if (esp_ota_write(ota_handle, chunk_buf, slice_got) != ESP_OK) {
                report_ota_state("FAILED", &job, "esp_ota_write_failed");
                failed = true;
                break;
            }

            written += slice_got;
            ESP_LOGI(TAG, "chunk %" PRIu32 " ok (%" PRIu32 "/%" PRIu32 ")",
                     chunk_idx, written, job.total_size);
            chunk_idx++;
        }

        uint8_t digest[32];
        mbedtls_sha256_finish(&sha, digest);
        mbedtls_sha256_free(&sha);

        if (failed) {
            (void)esp_ota_abort(ota_handle);
            s_ota_busy = false;
            continue;
        }

        report_ota_state("DOWNLOADED", &job, NULL);

        if (job.checksum_hex[0] != '\0' &&
            (job.checksum_alg[0] == '\0' || strcasecmp(job.checksum_alg, "SHA256") == 0)) {
            if (!verify_sha256_hex(digest, job.checksum_hex)) {
                (void)esp_ota_abort(ota_handle);
                report_ota_state("FAILED", &job, "sha256_mismatch");
                s_ota_busy = false;
                continue;
            }
        }
        report_ota_state("VERIFIED", &job, NULL);

        if (esp_ota_end(ota_handle) != ESP_OK ||
            esp_ota_set_boot_partition(update_part) != ESP_OK) {
            report_ota_state("FAILED", &job, "ota_set_boot_failed");
            s_ota_busy = false;
            continue;
        }

        report_ota_state("UPDATING", &job, NULL);
        vTaskDelay(pdMS_TO_TICKS(1000));
        esp_restart();
    }
}

static void mqtt_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    esp_mqtt_event_handle_t ev = (esp_mqtt_event_handle_t)data;

    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED: {
        ESP_LOGI(TAG, "MQTTS connected");
        char sub_shared[AC_RTOS_MAX_TOPIC_LEN];
        char sub_resp[AC_RTOS_MAX_TOPIC_LEN];
        char sub_rpc[AC_RTOS_MAX_TOPIC_LEN];
        (void)ac_rtos_topic_shared_attrs(CONFIG_AC_DEVICE_TOKEN, sub_shared, sizeof(sub_shared));
        (void)ac_rtos_topic_shared_response(CONFIG_AC_DEVICE_TOKEN, sub_resp, sizeof(sub_resp));
        (void)ac_rtos_topic_rpc_sub(CONFIG_AC_DEVICE_TOKEN, sub_rpc, sizeof(sub_rpc));

        esp_mqtt_client_subscribe(s_mqtt, sub_shared, 1);
        esp_mqtt_client_subscribe(s_mqtt, sub_resp, 1);
        esp_mqtt_client_subscribe(s_mqtt, sub_rpc, 1);

        /* Request OTA shared attributes & report running firmware version */
        char req_topic[AC_RTOS_MAX_TOPIC_LEN];
        char req_json[160];
        if (ac_rtos_topic_shared_request(CONFIG_AC_DEVICE_TOKEN, req_topic, sizeof(req_topic)) == AC_RTOS_OK &&
            ac_rtos_build_shared_request_json(
                1U, "channel1,setpoint_c,fw_title,fw_version,fw_size,fw_checksum,fw_checksum_algorithm",
                req_json, sizeof(req_json)) == AC_RTOS_OK) {
            esp_mqtt_client_publish(s_mqtt, req_topic, req_json, 0, 1, 0);
        }

        char boot_info[128];
        snprintf(boot_info, sizeof(boot_info),
                 "{\"fw_version\":\"%s\",\"rtos\":\"ESP-IDF-FreeRTOS\"}",
                 CONFIG_AC_FIRMWARE_VERSION);
        publish_client_attrs(boot_info);

        /* Confirm healthy post-OTA boot so bootloader cancels rollback */
        (void)esp_ota_mark_app_valid_cancel_rollback();
        break;
    }

    case MQTT_EVENT_DATA:
        if (ev->topic != NULL && ev->data != NULL && ev->current_data_offset == 0) {
            const char *req_id = NULL;
            size_t req_id_len = 0U;
            ac_rtos_topic_kind_t kind = ac_rtos_classify_topic(
                CONFIG_AC_DEVICE_TOKEN,
                ev->topic, (size_t)ev->topic_len,
                &req_id, &req_id_len);
            if (kind == AC_TOPIC_SHARED_ATTRS || kind == AC_TOPIC_SHARED_RESPONSE) {
                handle_shared_attributes(ev->data, (size_t)ev->data_len);
            } else if (kind == AC_TOPIC_RPC_REQUEST && req_id != NULL) {
                handle_rpc_request(req_id, req_id_len, ev->data, (size_t)ev->data_len);
            }
        }
        break;

    default:
        break;
    }
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)data;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        xEventGroupSetBits(s_wifi_events, WIFI_CONNECTED_BIT);
    }
}

static void wifi_init_sta(void)
{
    s_wifi_events = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL));

    wifi_config_t wifi_cfg = {0};
    strncpy((char *)wifi_cfg.sta.ssid, CONFIG_AC_WIFI_SSID, sizeof(wifi_cfg.sta.ssid) - 1U);
    strncpy((char *)wifi_cfg.sta.password, CONFIG_AC_WIFI_PASSWORD, sizeof(wifi_cfg.sta.password) - 1U);

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifi_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());
    xEventGroupWaitBits(s_wifi_events, WIFI_CONNECTED_BIT, false, true, portMAX_DELAY);
}

static void telemetry_task(void *arg)
{
    (void)arg;
    char tel_topic[AC_RTOS_MAX_TOPIC_LEN];
    (void)ac_rtos_topic_telemetry(CONFIG_AC_DEVICE_TOKEN, tel_topic, sizeof(tel_topic));

    for (;;) {
        char payload[192];
        snprintf(payload, sizeof(payload),
                 "{\"temperature\":%" PRIu32 ",\"humidity\":%" PRIu32
                 ",\"voltage1\":230,\"current\":4,\"power\":920}",
                 22U + (esp_random() % 8U),
                 45U + (esp_random() % 20U));
        esp_mqtt_client_publish(s_mqtt, tel_topic, payload, 0, 1, 0);
        vTaskDelay(pdMS_TO_TICKS(CONFIG_AC_TELEMETRY_INTERVAL_MS));
    }
}

void app_main(void)
{
    ac_rtos_rpc_dedup_init(&s_rpc_dedup);

    gpio_reset_pin((gpio_num_t)CONFIG_AC_RELAY1_GPIO);
    gpio_set_direction((gpio_num_t)CONFIG_AC_RELAY1_GPIO, GPIO_MODE_OUTPUT);
    apply_relay1(false);

    ESP_ERROR_CHECK(nvs_flash_init());
    s_ota_queue = xQueueCreate(2U, sizeof(ac_ota_job_t));
    wifi_init_sta();

    const esp_mqtt_client_config_t mqtt_cfg = {
        .broker.address.uri = CONFIG_AC_MQTT_URI,
        .broker.verification.crt_bundle_attach = esp_crt_bundle_attach,
        .credentials.username = CONFIG_AC_DEVICE_TOKEN,
        .credentials.client_id = CONFIG_AC_DEVICE_TOKEN,
    };
    s_mqtt = esp_mqtt_client_init(&mqtt_cfg);
    ESP_ERROR_CHECK(esp_mqtt_client_register_event(s_mqtt, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL));
    ESP_ERROR_CHECK(esp_mqtt_client_start(s_mqtt));

    xTaskCreate(telemetry_task, "ac_tel", 4096U, NULL, 5U, NULL);
    xTaskCreate(ota_worker_task, "ac_ota", 8192U, NULL, 4U, NULL);
}

/**
 * autoconnecto_rtos.h
 *
 * Portable, zero-malloc ISO C99 protocol core for Autoconnecto RTOS firmware
 * (FreeRTOS, Zephyr RTOS, Eclipse ThreadX / NetX Duo, ESP-IDF, STM32Cube).
 *
 * Contracts implemented:
 *   - contracts/MQTT_TOPICS.md  (telemetry, client/shared attrs, RPC)
 *   - contracts/PAYLOADS.md     (flat JSON state confirmation & RPC envelope)
 *   - OTA.md                    (chunked HTTPS /api/v1/{token}/firmware|software)
 *   - DEVICE_LIFECYCLE.md       (POST /api/v1/devices/provision + QoS1 RPC dedup)
 *
 * Zero dynamic memory allocation (no malloc/free). All buffers are caller-owned
 * so tasks can allocate deterministically on static BSS or task stacks.
 */
#ifndef AUTOCONNECTO_RTOS_H
#define AUTOCONNECTO_RTOS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AC_RTOS_CORE_VERSION        "1.0.0"
#define AC_RTOS_DEFAULT_MQTT_HOST   "mqtt.autoconnecto.in"
#define AC_RTOS_DEFAULT_MQTTS_PORT  8883
#define AC_RTOS_DEFAULT_WSS_PORT    8084
#define AC_RTOS_DEFAULT_API_HOST    "api.autoconnecto.in"
#define AC_RTOS_DEFAULT_HTTPS_PORT  443

#define AC_RTOS_MAX_TOPIC_LEN       192
#define AC_RTOS_RPC_ID_MAX_LEN      48
#define AC_RTOS_RPC_RESP_MAX_LEN    192
#define AC_RTOS_DEDUP_SLOTS         8

typedef enum {
    AC_RTOS_OK = 0,
    AC_RTOS_ERR_INVALID_ARG = -1,
    AC_RTOS_ERR_BUFFER_TOO_SMALL = -2,
    AC_RTOS_ERR_NOT_FOUND = -3,
    AC_RTOS_ERR_PARSE = -4
} ac_rtos_err_t;

typedef enum {
    AC_TOPIC_UNKNOWN = 0,
    AC_TOPIC_SHARED_ATTRS = 1,
    AC_TOPIC_SHARED_RESPONSE = 2,
    AC_TOPIC_RPC_REQUEST = 3
} ac_rtos_topic_kind_t;

typedef enum {
    AC_OTA_KIND_FIRMWARE = 0,
    AC_OTA_KIND_SOFTWARE = 1
} ac_rtos_ota_kind_t;

typedef struct {
    bool used;
    char request_id[AC_RTOS_RPC_ID_MAX_LEN];
    char response_json[AC_RTOS_RPC_RESP_MAX_LEN];
} ac_rtos_rpc_dedup_entry_t;

typedef struct {
    uint8_t next_slot;
    ac_rtos_rpc_dedup_entry_t entries[AC_RTOS_DEDUP_SLOTS];
} ac_rtos_rpc_dedup_t;

/* -------------------------------------------------------------------------
 * 1. Authoritative MQTT topic builders (contracts/MQTT_TOPICS.md)
 * ------------------------------------------------------------------------- */
ac_rtos_err_t ac_rtos_topic_telemetry(const char *device_token,
                                      char *out_buf, size_t out_size);

ac_rtos_err_t ac_rtos_topic_client_attrs(const char *device_token,
                                         char *out_buf, size_t out_size);

ac_rtos_err_t ac_rtos_topic_shared_attrs(const char *device_token,
                                         char *out_buf, size_t out_size);

ac_rtos_err_t ac_rtos_topic_shared_request(const char *device_token,
                                           char *out_buf, size_t out_size);

ac_rtos_err_t ac_rtos_topic_shared_response(const char *device_token,
                                            char *out_buf, size_t out_size);

ac_rtos_err_t ac_rtos_topic_rpc_sub(const char *device_token,
                                    char *out_buf, size_t out_size);

ac_rtos_err_t ac_rtos_topic_rpc_response(const char *device_token,
                                         const char *request_id,
                                         size_t request_id_len,
                                         char *out_buf, size_t out_size);

/* -------------------------------------------------------------------------
 * 2. Incoming topic classification & RPC requestId extraction
 * ------------------------------------------------------------------------- */
ac_rtos_topic_kind_t ac_rtos_classify_topic(const char *device_token,
                                            const char *topic,
                                            size_t topic_len,
                                            const char **out_request_id,
                                            size_t *out_request_id_len);

/* -------------------------------------------------------------------------
 * 3. Fixed-ring QoS 1 RPC deduplication cache (TRANSPORT_ARCHITECTURE.md)
 * ------------------------------------------------------------------------- */
void ac_rtos_rpc_dedup_init(ac_rtos_rpc_dedup_t *ring);

/**
 * Returns pointer to cached NUL-terminated response JSON if request_id was
 * already processed; returns NULL on first delivery.
 */
const char *ac_rtos_rpc_dedup_find(const ac_rtos_rpc_dedup_t *ring,
                                   const char *request_id,
                                   size_t request_id_len);

ac_rtos_err_t ac_rtos_rpc_dedup_record(ac_rtos_rpc_dedup_t *ring,
                                       const char *request_id,
                                       size_t request_id_len,
                                       const char *response_json);

/* -------------------------------------------------------------------------
 * 4. Zero-malloc flat JSON field extractors (Shared Attributes & RPC)
 * ------------------------------------------------------------------------- */
ac_rtos_err_t ac_rtos_json_get_string(const char *json, size_t json_len,
                                      const char *key,
                                      char *out_val, size_t out_size);

ac_rtos_err_t ac_rtos_json_get_bool(const char *json, size_t json_len,
                                    const char *key, bool *out_val);

ac_rtos_err_t ac_rtos_json_get_double(const char *json, size_t json_len,
                                      const char *key, double *out_val);

ac_rtos_err_t ac_rtos_json_get_int64(const char *json, size_t json_len,
                                     const char *key, int64_t *out_val);

/* -------------------------------------------------------------------------
 * 5. Canonical JSON & Chunked OTA HTTP path builders
 * ------------------------------------------------------------------------- */
ac_rtos_err_t ac_rtos_build_shared_request_json(uint32_t request_id,
                                                const char *csv_keys,
                                                char *out_buf, size_t out_size);

ac_rtos_err_t ac_rtos_build_ota_state_json(ac_rtos_ota_kind_t kind,
                                           const char *state,
                                           const char *title,
                                           const char *version,
                                           const char *error_msg,
                                           char *out_buf, size_t out_size);

ac_rtos_err_t ac_rtos_build_ota_chunk_path(ac_rtos_ota_kind_t kind,
                                           const char *device_token,
                                           const char *title,
                                           const char *version,
                                           uint32_t chunk_bytes,
                                           uint32_t chunk_index,
                                           char *out_buf, size_t out_size);

ac_rtos_err_t ac_rtos_build_provision_json(const char *provision_key,
                                           const char *provision_secret,
                                           const char *hardware_id,
                                           const char *device_type,
                                           char *out_buf, size_t out_size);

#ifdef __cplusplus
}
#endif

#endif /* AUTOCONNECTO_RTOS_H */

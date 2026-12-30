/**
 * autoconnecto_rtos.c
 *
 * Portable, zero-malloc ISO C99 protocol core for Autoconnecto RTOS firmware.
 */
#include "autoconnecto_rtos.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool is_valid_token(const char *tok)
{
    if (tok == NULL || tok[0] == '\0') {
        return false;
    }
    for (const char *p = tok; *p != '\0'; ++p) {
        if (*p == '/' || *p == '+' || *p == '#' || isspace((unsigned char)*p)) {
            return false;
        }
    }
    return true;
}

static ac_rtos_err_t build_simple_topic(const char *token,
                                        const char *suffix,
                                        char *out_buf,
                                        size_t out_size)
{
    if (!is_valid_token(token) || suffix == NULL || out_buf == NULL || out_size == 0U) {
        return AC_RTOS_ERR_INVALID_ARG;
    }
    int n = snprintf(out_buf, out_size, "devices/%s/%s", token, suffix);
    if (n < 0 || (size_t)n >= out_size) {
        return AC_RTOS_ERR_BUFFER_TOO_SMALL;
    }
    return AC_RTOS_OK;
}

ac_rtos_err_t ac_rtos_topic_telemetry(const char *device_token,
                                      char *out_buf, size_t out_size)
{
    return build_simple_topic(device_token, "telemetry", out_buf, out_size);
}

ac_rtos_err_t ac_rtos_topic_client_attrs(const char *device_token,
                                         char *out_buf, size_t out_size)
{
    return build_simple_topic(device_token, "attributes/client", out_buf, out_size);
}

ac_rtos_err_t ac_rtos_topic_shared_attrs(const char *device_token,
                                         char *out_buf, size_t out_size)
{
    return build_simple_topic(device_token, "attributes/shared", out_buf, out_size);
}

ac_rtos_err_t ac_rtos_topic_shared_request(const char *device_token,
                                           char *out_buf, size_t out_size)
{
    return build_simple_topic(device_token, "attributes/shared/request", out_buf, out_size);
}

ac_rtos_err_t ac_rtos_topic_shared_response(const char *device_token,
                                            char *out_buf, size_t out_size)
{
    return build_simple_topic(device_token, "attributes/shared/response", out_buf, out_size);
}

ac_rtos_err_t ac_rtos_topic_rpc_sub(const char *device_token,
                                    char *out_buf, size_t out_size)
{
    return build_simple_topic(device_token, "rpc/request/+", out_buf, out_size);
}

ac_rtos_err_t ac_rtos_topic_rpc_response(const char *device_token,
                                         const char *request_id,
                                         size_t request_id_len,
                                         char *out_buf, size_t out_size)
{
    if (!is_valid_token(device_token) || request_id == NULL || request_id_len == 0U ||
        out_buf == NULL || out_size == 0U) {
        return AC_RTOS_ERR_INVALID_ARG;
    }
    for (size_t i = 0; i < request_id_len; ++i) {
        char c = request_id[i];
        if (c == '\0' || c == '/' || c == '+' || c == '#') {
            return AC_RTOS_ERR_INVALID_ARG;
        }
    }
    int n = snprintf(out_buf, out_size, "devices/%s/rpc/response/%.*s",
                     device_token, (int)request_id_len, request_id);
    if (n < 0 || (size_t)n >= out_size) {
        return AC_RTOS_ERR_BUFFER_TOO_SMALL;
    }
    return AC_RTOS_OK;
}

ac_rtos_topic_kind_t ac_rtos_classify_topic(const char *device_token,
                                            const char *topic,
                                            size_t topic_len,
                                            const char **out_request_id,
                                            size_t *out_request_id_len)
{
    if (out_request_id != NULL) {
        *out_request_id = NULL;
    }
    if (out_request_id_len != NULL) {
        *out_request_id_len = 0U;
    }
    if (!is_valid_token(device_token) || topic == NULL || topic_len == 0U) {
        return AC_TOPIC_UNKNOWN;
    }

    const char *prefix = "devices/";
    const size_t prefix_len = 8U;
    const size_t tok_len = strlen(device_token);

    if (topic_len <= prefix_len + tok_len + 1U) {
        return AC_TOPIC_UNKNOWN;
    }
    if (memcmp(topic, prefix, prefix_len) != 0) {
        return AC_TOPIC_UNKNOWN;
    }
    if (memcmp(topic + prefix_len, device_token, tok_len) != 0) {
        return AC_TOPIC_UNKNOWN;
    }
    if (topic[prefix_len + tok_len] != '/') {
        return AC_TOPIC_UNKNOWN;
    }

    const char *rest = topic + prefix_len + tok_len + 1U;
    const size_t rest_len = topic_len - (prefix_len + tok_len + 1U);

    const char *k_shared = "attributes/shared";
    const size_t k_shared_len = 17U;
    if (rest_len == k_shared_len && memcmp(rest, k_shared, k_shared_len) == 0) {
        return AC_TOPIC_SHARED_ATTRS;
    }

    const char *k_shared_resp = "attributes/shared/response";
    const size_t k_shared_resp_len = 26U;
    if (rest_len == k_shared_resp_len &&
        memcmp(rest, k_shared_resp, k_shared_resp_len) == 0) {
        return AC_TOPIC_SHARED_RESPONSE;
    }

    const char *k_rpc_req = "rpc/request/";
    const size_t k_rpc_req_len = 12U;
    if (rest_len > k_rpc_req_len && memcmp(rest, k_rpc_req, k_rpc_req_len) == 0) {
        const char *req_id = rest + k_rpc_req_len;
        const size_t req_len = rest_len - k_rpc_req_len;
        for (size_t i = 0; i < req_len; ++i) {
            if (req_id[i] == '/' || req_id[i] == '\0') {
                return AC_TOPIC_UNKNOWN;
            }
        }
        if (out_request_id != NULL) {
            *out_request_id = req_id;
        }
        if (out_request_id_len != NULL) {
            *out_request_id_len = req_len;
        }
        return AC_TOPIC_RPC_REQUEST;
    }

    return AC_TOPIC_UNKNOWN;
}

void ac_rtos_rpc_dedup_init(ac_rtos_rpc_dedup_t *ring)
{
    if (ring == NULL) {
        return;
    }
    memset(ring, 0, sizeof(*ring));
}

const char *ac_rtos_rpc_dedup_find(const ac_rtos_rpc_dedup_t *ring,
                                   const char *request_id,
                                   size_t request_id_len)
{
    if (ring == NULL || request_id == NULL || request_id_len == 0U ||
        request_id_len >= AC_RTOS_RPC_ID_MAX_LEN) {
        return NULL;
    }
    for (size_t i = 0; i < AC_RTOS_DEDUP_SLOTS; ++i) {
        const ac_rtos_rpc_dedup_entry_t *e = &ring->entries[i];
        if (e->used && strlen(e->request_id) == request_id_len &&
            memcmp(e->request_id, request_id, request_id_len) == 0) {
            return e->response_json;
        }
    }
    return NULL;
}

ac_rtos_err_t ac_rtos_rpc_dedup_record(ac_rtos_rpc_dedup_t *ring,
                                       const char *request_id,
                                       size_t request_id_len,
                                       const char *response_json)
{
    if (ring == NULL || request_id == NULL || request_id_len == 0U ||
        response_json == NULL) {
        return AC_RTOS_ERR_INVALID_ARG;
    }
    if (request_id_len >= AC_RTOS_RPC_ID_MAX_LEN ||
        strlen(response_json) >= AC_RTOS_RPC_RESP_MAX_LEN) {
        return AC_RTOS_ERR_BUFFER_TOO_SMALL;
    }

    /* Update in place if request_id already exists */
    for (size_t i = 0; i < AC_RTOS_DEDUP_SLOTS; ++i) {
        ac_rtos_rpc_dedup_entry_t *e = &ring->entries[i];
        if (e->used && strlen(e->request_id) == request_id_len &&
            memcmp(e->request_id, request_id, request_id_len) == 0) {
            strcpy(e->response_json, response_json);
            return AC_RTOS_OK;
        }
    }

    ac_rtos_rpc_dedup_entry_t *slot = &ring->entries[ring->next_slot];
    slot->used = true;
    memcpy(slot->request_id, request_id, request_id_len);
    slot->request_id[request_id_len] = '\0';
    strcpy(slot->response_json, response_json);
    ring->next_slot = (uint8_t)((ring->next_slot + 1U) % AC_RTOS_DEDUP_SLOTS);
    return AC_RTOS_OK;
}

/* -------------------------------------------------------------------------
 * Zero-malloc JSON value locator (skips string literals & nested structures
 * when matching keys at the current object depth or inside nested objects).
 * ------------------------------------------------------------------------- */
static const char *skip_ws(const char *p, const char *end)
{
    while (p < end && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) {
        ++p;
    }
    return p;
}

static const char *find_json_key_value(const char *json, size_t json_len,
                                       const char *key, const char **out_end)
{
    if (json == NULL || json_len == 0U || key == NULL || key[0] == '\0') {
        return NULL;
    }
    const size_t key_len = strlen(key);
    const char *p = json;
    const char *end = json + json_len;
    if (out_end != NULL) {
        *out_end = end;
    }

    while (p < end) {
        if (*p != '"') {
            ++p;
            continue;
        }
        const char *str_start = p + 1;
        const char *q = str_start;
        bool escaped = false;
        while (q < end) {
            if (escaped) {
                escaped = false;
            } else if (*q == '\\') {
                escaped = true;
            } else if (*q == '"') {
                break;
            }
            ++q;
        }
        if (q >= end) {
            return NULL;
        }
        const size_t tok_len = (size_t)(q - str_start);
        const char *after_quote = skip_ws(q + 1, end);

        /* A JSON object key is immediately followed by ':' */
        if (after_quote < end && *after_quote == ':') {
            const char *val_start = skip_ws(after_quote + 1, end);
            if (tok_len == key_len && memcmp(str_start, key, key_len) == 0) {
                return val_start;
            }
            p = val_start;
        } else {
            p = q + 1;
        }
    }
    return NULL;
}

ac_rtos_err_t ac_rtos_json_get_string(const char *json, size_t json_len,
                                      const char *key,
                                      char *out_val, size_t out_size)
{
    if (out_val == NULL || out_size == 0U) {
        return AC_RTOS_ERR_INVALID_ARG;
    }
    const char *end = NULL;
    const char *v = find_json_key_value(json, json_len, key, &end);
    if (v == NULL) {
        return AC_RTOS_ERR_NOT_FOUND;
    }
    if (v >= end || *v != '"') {
        return AC_RTOS_ERR_PARSE;
    }
    ++v;
    size_t w = 0U;
    while (v < end && *v != '"') {
        char c = *v++;
        if (c == '\\') {
            if (v >= end) {
                return AC_RTOS_ERR_PARSE;
            }
            char esc = *v++;
            switch (esc) {
            case '"':  c = '"'; break;
            case '\\': c = '\\'; break;
            case '/':  c = '/'; break;
            case 'n':  c = '\n'; break;
            case 'r':  c = '\r'; break;
            case 't':  c = '\t'; break;
            default:   c = esc; break;
            }
        }
        if (w + 1U >= out_size) {
            return AC_RTOS_ERR_BUFFER_TOO_SMALL;
        }
        out_val[w++] = c;
    }
    if (v >= end || *v != '"') {
        return AC_RTOS_ERR_PARSE;
    }
    out_val[w] = '\0';
    return AC_RTOS_OK;
}

ac_rtos_err_t ac_rtos_json_get_bool(const char *json, size_t json_len,
                                    const char *key, bool *out_val)
{
    if (out_val == NULL) {
        return AC_RTOS_ERR_INVALID_ARG;
    }
    const char *end = NULL;
    const char *v = find_json_key_value(json, json_len, key, &end);
    if (v == NULL) {
        return AC_RTOS_ERR_NOT_FOUND;
    }
    const size_t rem = (size_t)(end - v);
    if (rem >= 4U && memcmp(v, "true", 4U) == 0) {
        *out_val = true;
        return AC_RTOS_OK;
    }
    if (rem >= 5U && memcmp(v, "false", 5U) == 0) {
        *out_val = false;
        return AC_RTOS_OK;
    }
    /* Also accept integer 1 / 0 for numeric coil representations */
    if (rem >= 1U && (*v == '1' || *v == '0')) {
        const char next = (rem > 1U) ? v[1] : '\0';
        if (next == '\0' || next == ',' || next == '}' || isspace((unsigned char)next)) {
            *out_val = (*v == '1');
            return AC_RTOS_OK;
        }
    }
    return AC_RTOS_ERR_PARSE;
}

ac_rtos_err_t ac_rtos_json_get_double(const char *json, size_t json_len,
                                      const char *key, double *out_val)
{
    if (out_val == NULL) {
        return AC_RTOS_ERR_INVALID_ARG;
    }
    const char *end = NULL;
    const char *v = find_json_key_value(json, json_len, key, &end);
    if (v == NULL) {
        return AC_RTOS_ERR_NOT_FOUND;
    }
    char num_buf[48];
    size_t n = 0U;
    while (v < end && n + 1U < sizeof(num_buf)) {
        char c = *v;
        if ((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.' ||
            c == 'e' || c == 'E') {
            num_buf[n++] = c;
            ++v;
        } else {
            break;
        }
    }
    if (n == 0U) {
        return AC_RTOS_ERR_PARSE;
    }
    num_buf[n] = '\0';
    char *parse_end = NULL;
    double parsed = strtod(num_buf, &parse_end);
    if (parse_end == num_buf || *parse_end != '\0') {
        return AC_RTOS_ERR_PARSE;
    }
    *out_val = parsed;
    return AC_RTOS_OK;
}

ac_rtos_err_t ac_rtos_json_get_int64(const char *json, size_t json_len,
                                     const char *key, int64_t *out_val)
{
    if (out_val == NULL) {
        return AC_RTOS_ERR_INVALID_ARG;
    }
    const char *end = NULL;
    const char *v = find_json_key_value(json, json_len, key, &end);
    if (v == NULL) {
        return AC_RTOS_ERR_NOT_FOUND;
    }
    char num_buf[32];
    size_t n = 0U;
    while (v < end && n + 1U < sizeof(num_buf)) {
        char c = *v;
        if ((c >= '0' && c <= '9') || c == '-' || c == '+') {
            num_buf[n++] = c;
            ++v;
        } else {
            break;
        }
    }
    if (n == 0U) {
        return AC_RTOS_ERR_PARSE;
    }
    num_buf[n] = '\0';
    char *parse_end = NULL;
    long long parsed = strtoll(num_buf, &parse_end, 10);
    if (parse_end == num_buf || *parse_end != '\0') {
        return AC_RTOS_ERR_PARSE;
    }
    *out_val = (int64_t)parsed;
    return AC_RTOS_OK;
}

/* -------------------------------------------------------------------------
 * Safe JSON & URL escaping helpers
 * ------------------------------------------------------------------------- */
static ac_rtos_err_t append_raw(char *buf, size_t cap, size_t *pos, const char *s)
{
    size_t len = strlen(s);
    if (*pos + len >= cap) {
        return AC_RTOS_ERR_BUFFER_TOO_SMALL;
    }
    memcpy(buf + *pos, s, len);
    *pos += len;
    buf[*pos] = '\0';
    return AC_RTOS_OK;
}

static ac_rtos_err_t append_json_str(char *buf, size_t cap, size_t *pos, const char *s)
{
    if (*pos + 2U >= cap) {
        return AC_RTOS_ERR_BUFFER_TOO_SMALL;
    }
    buf[(*pos)++] = '"';
    for (const char *p = s; *p != '\0'; ++p) {
        unsigned char c = (unsigned char)*p;
        const char *esc = NULL;
        if (c == '"') {
            esc = "\\\"";
        } else if (c == '\\') {
            esc = "\\\\";
        } else if (c == '\n') {
            esc = "\\n";
        } else if (c == '\r') {
            esc = "\\r";
        } else if (c == '\t') {
            esc = "\\t";
        }
        if (esc != NULL) {
            if (*pos + 2U >= cap) {
                return AC_RTOS_ERR_BUFFER_TOO_SMALL;
            }
            buf[(*pos)++] = esc[0];
            buf[(*pos)++] = esc[1];
        } else if (c >= 0x20U) {
            if (*pos + 1U >= cap) {
                return AC_RTOS_ERR_BUFFER_TOO_SMALL;
            }
            buf[(*pos)++] = (char)c;
        }
    }
    if (*pos + 1U >= cap) {
        return AC_RTOS_ERR_BUFFER_TOO_SMALL;
    }
    buf[(*pos)++] = '"';
    buf[*pos] = '\0';
    return AC_RTOS_OK;
}

static ac_rtos_err_t append_url_encoded(char *buf, size_t cap, size_t *pos, const char *s)
{
    static const char kHex[] = "0123456789ABCDEF";
    for (const char *p = s; *p != '\0'; ++p) {
        unsigned char c = (unsigned char)*p;
        bool unreserved = ((c >= 'A' && c <= 'Z') ||
                           (c >= 'a' && c <= 'z') ||
                           (c >= '0' && c <= '9') ||
                           c == '-' || c == '_' || c == '.' || c == '~');
        if (unreserved) {
            if (*pos + 1U >= cap) {
                return AC_RTOS_ERR_BUFFER_TOO_SMALL;
            }
            buf[(*pos)++] = (char)c;
        } else {
            if (*pos + 3U >= cap) {
                return AC_RTOS_ERR_BUFFER_TOO_SMALL;
            }
            buf[(*pos)++] = '%';
            buf[(*pos)++] = kHex[(c >> 4) & 0x0FU];
            buf[(*pos)++] = kHex[c & 0x0FU];
        }
    }
    buf[*pos] = '\0';
    return AC_RTOS_OK;
}

ac_rtos_err_t ac_rtos_build_shared_request_json(uint32_t request_id,
                                                const char *csv_keys,
                                                char *out_buf, size_t out_size)
{
    if (out_buf == NULL || out_size == 0U) {
        return AC_RTOS_ERR_INVALID_ARG;
    }
    char head[48];
    snprintf(head, sizeof(head), "{\"requestId\":%lu", (unsigned long)request_id);
    size_t pos = 0U;
    out_buf[0] = '\0';
    ac_rtos_err_t rc = append_raw(out_buf, out_size, &pos, head);
    if (rc != AC_RTOS_OK) {
        return rc;
    }
    if (csv_keys != NULL && csv_keys[0] != '\0') {
        rc = append_raw(out_buf, out_size, &pos, ",\"keys\":");
        if (rc != AC_RTOS_OK) {
            return rc;
        }
        rc = append_json_str(out_buf, out_size, &pos, csv_keys);
        if (rc != AC_RTOS_OK) {
            return rc;
        }
    }
    return append_raw(out_buf, out_size, &pos, "}");
}

ac_rtos_err_t ac_rtos_build_ota_state_json(ac_rtos_ota_kind_t kind,
                                           const char *state,
                                           const char *title,
                                           const char *version,
                                           const char *error_msg,
                                           char *out_buf, size_t out_size)
{
    if (state == NULL || state[0] == '\0' || title == NULL || version == NULL ||
        out_buf == NULL || out_size == 0U) {
        return AC_RTOS_ERR_INVALID_ARG;
    }
    const char *p = (kind == AC_OTA_KIND_SOFTWARE) ? "sw" : "fw";
    size_t pos = 0U;
    out_buf[0] = '\0';

    char key_buf[24];
    snprintf(key_buf, sizeof(key_buf), "{\"%s_state\":", p);
    ac_rtos_err_t rc = append_raw(out_buf, out_size, &pos, key_buf);
    if (rc != AC_RTOS_OK) return rc;
    rc = append_json_str(out_buf, out_size, &pos, state);
    if (rc != AC_RTOS_OK) return rc;

    snprintf(key_buf, sizeof(key_buf), ",\"%s_title\":", p);
    rc = append_raw(out_buf, out_size, &pos, key_buf);
    if (rc != AC_RTOS_OK) return rc;
    rc = append_json_str(out_buf, out_size, &pos, title);
    if (rc != AC_RTOS_OK) return rc;

    snprintf(key_buf, sizeof(key_buf), ",\"%s_version\":", p);
    rc = append_raw(out_buf, out_size, &pos, key_buf);
    if (rc != AC_RTOS_OK) return rc;
    rc = append_json_str(out_buf, out_size, &pos, version);
    if (rc != AC_RTOS_OK) return rc;

    if (error_msg != NULL && error_msg[0] != '\0') {
        snprintf(key_buf, sizeof(key_buf), ",\"%s_error\":", p);
        rc = append_raw(out_buf, out_size, &pos, key_buf);
        if (rc != AC_RTOS_OK) return rc;
        rc = append_json_str(out_buf, out_size, &pos, error_msg);
        if (rc != AC_RTOS_OK) return rc;
    }
    return append_raw(out_buf, out_size, &pos, "}");
}

ac_rtos_err_t ac_rtos_build_ota_chunk_path(ac_rtos_ota_kind_t kind,
                                           const char *device_token,
                                           const char *title,
                                           const char *version,
                                           uint32_t chunk_bytes,
                                           uint32_t chunk_index,
                                           char *out_buf, size_t out_size)
{
    if (!is_valid_token(device_token) || title == NULL || title[0] == '\0' ||
        version == NULL || version[0] == '\0' || chunk_bytes == 0U ||
        out_buf == NULL || out_size == 0U) {
        return AC_RTOS_ERR_INVALID_ARG;
    }
    const char *endpoint = (kind == AC_OTA_KIND_SOFTWARE) ? "software" : "firmware";
    size_t pos = 0U;
    out_buf[0] = '\0';

    ac_rtos_err_t rc = append_raw(out_buf, out_size, &pos, "/api/v1/");
    if (rc != AC_RTOS_OK) return rc;
    rc = append_url_encoded(out_buf, out_size, &pos, device_token);
    if (rc != AC_RTOS_OK) return rc;
    rc = append_raw(out_buf, out_size, &pos, "/");
    if (rc != AC_RTOS_OK) return rc;
    rc = append_raw(out_buf, out_size, &pos, endpoint);
    if (rc != AC_RTOS_OK) return rc;
    rc = append_raw(out_buf, out_size, &pos, "?title=");
    if (rc != AC_RTOS_OK) return rc;
    rc = append_url_encoded(out_buf, out_size, &pos, title);
    if (rc != AC_RTOS_OK) return rc;
    rc = append_raw(out_buf, out_size, &pos, "&version=");
    if (rc != AC_RTOS_OK) return rc;
    rc = append_url_encoded(out_buf, out_size, &pos, version);
    if (rc != AC_RTOS_OK) return rc;

    char tail[64];
    snprintf(tail, sizeof(tail), "&size=%lu&chunk=%lu",
             (unsigned long)chunk_bytes, (unsigned long)chunk_index);
    return append_raw(out_buf, out_size, &pos, tail);
}

ac_rtos_err_t ac_rtos_build_provision_json(const char *provision_key,
                                           const char *provision_secret,
                                           const char *hardware_id,
                                           const char *device_type,
                                           char *out_buf, size_t out_size)
{
    if (provision_key == NULL || provision_key[0] == '\0' ||
        provision_secret == NULL || provision_secret[0] == '\0' ||
        hardware_id == NULL || hardware_id[0] == '\0' ||
        out_buf == NULL || out_size == 0U) {
        return AC_RTOS_ERR_INVALID_ARG;
    }
    size_t pos = 0U;
    out_buf[0] = '\0';

    ac_rtos_err_t rc = append_raw(out_buf, out_size, &pos, "{\"provisionKey\":");
    if (rc != AC_RTOS_OK) return rc;
    rc = append_json_str(out_buf, out_size, &pos, provision_key);
    if (rc != AC_RTOS_OK) return rc;

    rc = append_raw(out_buf, out_size, &pos, ",\"provisionSecret\":");
    if (rc != AC_RTOS_OK) return rc;
    rc = append_json_str(out_buf, out_size, &pos, provision_secret);
    if (rc != AC_RTOS_OK) return rc;

    rc = append_raw(out_buf, out_size, &pos, ",\"hardwareId\":");
    if (rc != AC_RTOS_OK) return rc;
    rc = append_json_str(out_buf, out_size, &pos, hardware_id);
    if (rc != AC_RTOS_OK) return rc;

    if (device_type != NULL && device_type[0] != '\0') {
        rc = append_raw(out_buf, out_size, &pos, ",\"deviceType\":");
        if (rc != AC_RTOS_OK) return rc;
        rc = append_json_str(out_buf, out_size, &pos, device_type);
        if (rc != AC_RTOS_OK) return rc;
    }
    return append_raw(out_buf, out_size, &pos, "}");
}

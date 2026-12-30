/**
 * test_autoconnecto_rtos.c
 *
 * Host & CI C99 unit-test suite for autoconnecto_rtos.c.
 * Compile & run:
 *   gcc -std=c99 -Wall -Wextra -Werror -pedantic \
 *       autoconnecto_rtos.c test_autoconnecto_rtos.c -o test_rtos && ./test_rtos
 */
#include "autoconnecto_isrg_roots_c.h"
#include "autoconnecto_rtos.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define ASSERT_TRUE(cond, msg)                                                 \
    do {                                                                       \
        if (!(cond)) {                                                         \
            fprintf(stderr, "FAIL [%s:%d]: %s\n", __FILE__, __LINE__, (msg));  \
            return 1;                                                          \
        }                                                                      \
    } while (0)

#define ASSERT_STR_EQ(actual, expected, msg)                                   \
    do {                                                                       \
        if (strcmp((actual), (expected)) != 0) {                               \
            fprintf(stderr, "FAIL [%s:%d]: %s (got '%s', expected '%s')\n",    \
                    __FILE__, __LINE__, (msg), (actual), (expected));          \
            return 1;                                                          \
        }                                                                      \
    } while (0)

static int test_topics_and_classifier(void)
{
    const char *tok = "ac_tok_demo123";
    char buf[AC_RTOS_MAX_TOPIC_LEN];

    ASSERT_TRUE(ac_rtos_topic_telemetry(tok, buf, sizeof(buf)) == AC_RTOS_OK, "telemetry topic");
    ASSERT_STR_EQ(buf, "devices/ac_tok_demo123/telemetry", "telemetry path");

    ASSERT_TRUE(ac_rtos_topic_client_attrs(tok, buf, sizeof(buf)) == AC_RTOS_OK, "client attrs");
    ASSERT_STR_EQ(buf, "devices/ac_tok_demo123/attributes/client", "client path");

    ASSERT_TRUE(ac_rtos_topic_shared_attrs(tok, buf, sizeof(buf)) == AC_RTOS_OK, "shared attrs");
    ASSERT_STR_EQ(buf, "devices/ac_tok_demo123/attributes/shared", "shared path");

    ASSERT_TRUE(ac_rtos_topic_shared_request(tok, buf, sizeof(buf)) == AC_RTOS_OK, "shared req");
    ASSERT_STR_EQ(buf, "devices/ac_tok_demo123/attributes/shared/request", "shared req path");

    ASSERT_TRUE(ac_rtos_topic_shared_response(tok, buf, sizeof(buf)) == AC_RTOS_OK, "shared resp");
    ASSERT_STR_EQ(buf, "devices/ac_tok_demo123/attributes/shared/response", "shared resp path");

    ASSERT_TRUE(ac_rtos_topic_rpc_sub(tok, buf, sizeof(buf)) == AC_RTOS_OK, "rpc sub");
    ASSERT_STR_EQ(buf, "devices/ac_tok_demo123/rpc/request/+", "rpc sub path");

    ASSERT_TRUE(ac_rtos_topic_rpc_response(tok, "req_99", 6U, buf, sizeof(buf)) == AC_RTOS_OK, "rpc resp");
    ASSERT_STR_EQ(buf, "devices/ac_tok_demo123/rpc/response/req_99", "rpc resp path");

    /* Buffer overflow & invalid wildcard token rejection */
    ASSERT_TRUE(ac_rtos_topic_telemetry(tok, buf, 10U) == AC_RTOS_ERR_BUFFER_TOO_SMALL, "small buf");
    ASSERT_TRUE(ac_rtos_topic_telemetry("bad/tok", buf, sizeof(buf)) == AC_RTOS_ERR_INVALID_ARG, "slash tok");
    ASSERT_TRUE(ac_rtos_topic_rpc_response(tok, "bad/id", 6U, buf, sizeof(buf)) == AC_RTOS_ERR_INVALID_ARG, "slash reqId");

    /* Classifier */
    const char *req_id = NULL;
    size_t req_len = 0U;
    const char *t1 = "devices/ac_tok_demo123/attributes/shared";
    ASSERT_TRUE(ac_rtos_classify_topic(tok, t1, strlen(t1), &req_id, &req_len) == AC_TOPIC_SHARED_ATTRS, "classify shared");

    const char *t2 = "devices/ac_tok_demo123/attributes/shared/response";
    ASSERT_TRUE(ac_rtos_classify_topic(tok, t2, strlen(t2), &req_id, &req_len) == AC_TOPIC_SHARED_RESPONSE, "classify shared resp");

    const char *t3 = "devices/ac_tok_demo123/rpc/request/1766920000123";
    ASSERT_TRUE(ac_rtos_classify_topic(tok, t3, strlen(t3), &req_id, &req_len) == AC_TOPIC_RPC_REQUEST, "classify rpc");
    ASSERT_TRUE(req_id != NULL && req_len == 13U && memcmp(req_id, "1766920000123", 13U) == 0, "extracted req_id");

    const char *wrong_tok = "devices/other_device/rpc/request/123";
    ASSERT_TRUE(ac_rtos_classify_topic(tok, wrong_tok, strlen(wrong_tok), &req_id, &req_len) == AC_TOPIC_UNKNOWN, "reject other device");

    return 0;
}

static int test_rpc_dedup_ring(void)
{
    ac_rtos_rpc_dedup_t ring;
    ac_rtos_rpc_dedup_init(&ring);

    ASSERT_TRUE(ac_rtos_rpc_dedup_find(&ring, "cmd_1", 5U) == NULL, "initially empty");
    ASSERT_TRUE(ac_rtos_rpc_dedup_record(&ring, "cmd_1", 5U, "{\"success\":true}") == AC_RTOS_OK, "record cmd_1");
    const char *hit = ac_rtos_rpc_dedup_find(&ring, "cmd_1", 5U);
    ASSERT_TRUE(hit != NULL, "hit cmd_1");
    ASSERT_STR_EQ(hit, "{\"success\":true}", "cached ack matches");

    /* Fill past AC_RTOS_DEDUP_SLOTS (8) and verify oldest slot evicts cleanly */
    for (int i = 2; i <= 10; ++i) {
        char id[16];
        snprintf(id, sizeof(id), "cmd_%d", i);
        ASSERT_TRUE(ac_rtos_rpc_dedup_record(&ring, id, strlen(id), "{\"ok\":1}") == AC_RTOS_OK, "record ring");
    }
    ASSERT_TRUE(ac_rtos_rpc_dedup_find(&ring, "cmd_1", 5U) == NULL, "cmd_1 evicted");
    ASSERT_TRUE(ac_rtos_rpc_dedup_find(&ring, "cmd_10", 6U) != NULL, "cmd_10 retained");
    return 0;
}

static int test_json_and_builders(void)
{
    const char *rpc_payload =
        "{\"method\":\"set_channel_state\",\"params\":{\"channel1\":true,\"setpoint_c\":-18.5,\"count\":42,\"note\":\"pump \\\"A\\\"\"},\"requestId\":\"991\"}";
    const size_t len = strlen(rpc_payload);

    char str_val[64];
    bool bool_val = false;
    double dbl_val = 0.0;
    int64_t i64_val = 0;

    ASSERT_TRUE(ac_rtos_json_get_string(rpc_payload, len, "method", str_val, sizeof(str_val)) == AC_RTOS_OK, "get method");
    ASSERT_STR_EQ(str_val, "set_channel_state", "method value");

    ASSERT_TRUE(ac_rtos_json_get_string(rpc_payload, len, "note", str_val, sizeof(str_val)) == AC_RTOS_OK, "get escaped string");
    ASSERT_STR_EQ(str_val, "pump \"A\"", "unescaped quote");

    ASSERT_TRUE(ac_rtos_json_get_bool(rpc_payload, len, "channel1", &bool_val) == AC_RTOS_OK && bool_val == true, "get bool");
    ASSERT_TRUE(ac_rtos_json_get_double(rpc_payload, len, "setpoint_c", &dbl_val) == AC_RTOS_OK && fabs(dbl_val - (-18.5)) < 1e-6, "get double");
    ASSERT_TRUE(ac_rtos_json_get_int64(rpc_payload, len, "count", &i64_val) == AC_RTOS_OK && i64_val == 42, "get int64");

    char out[256];
    ASSERT_TRUE(ac_rtos_build_shared_request_json(101U, "channel1,fw_version", out, sizeof(out)) == AC_RTOS_OK, "shared req json");
    ASSERT_STR_EQ(out, "{\"requestId\":101,\"keys\":\"channel1,fw_version\"}", "shared req body");

    ASSERT_TRUE(ac_rtos_build_ota_state_json(AC_OTA_KIND_FIRMWARE, "DOWNLOADING", "chiller ctrl", "2.1.0", NULL, out, sizeof(out)) == AC_RTOS_OK, "ota state json");
    ASSERT_STR_EQ(out, "{\"fw_state\":\"DOWNLOADING\",\"fw_title\":\"chiller ctrl\",\"fw_version\":\"2.1.0\"}", "ota state body");

    ASSERT_TRUE(ac_rtos_build_ota_chunk_path(AC_OTA_KIND_FIRMWARE, "tok_1", "chiller ctrl", "2.1.0+rc1", 4096U, 3U, out, sizeof(out)) == AC_RTOS_OK, "ota chunk url");
    ASSERT_STR_EQ(out, "/api/v1/tok_1/firmware?title=chiller%20ctrl&version=2.1.0%2Brc1&size=4096&chunk=3", "ota chunk encoded url");

    ASSERT_TRUE(ac_rtos_build_provision_json("apk_1", "aps_2", "stm32-001", "mfm_meter", out, sizeof(out)) == AC_RTOS_OK, "provision json");
    ASSERT_STR_EQ(out, "{\"provisionKey\":\"apk_1\",\"provisionSecret\":\"aps_2\",\"hardwareId\":\"stm32-001\",\"deviceType\":\"mfm_meter\"}", "provision body");

    /* Confirm PEM root bundle links cleanly in pure C99 */
    ASSERT_TRUE(sizeof(AC_ISRG_ROOTS_PEM) > 1800U && strstr(AC_ISRG_ROOTS_PEM, "BEGIN CERTIFICATE") != NULL, "isrg roots pem");
    return 0;
}

int main(void)
{
    if (test_topics_and_classifier() != 0) return 1;
    if (test_rpc_dedup_ring() != 0) return 1;
    if (test_json_and_builders() != 0) return 1;
    printf("autoconnecto_rtos C99 unit tests: ALL PASSED\n");
    return 0;
}

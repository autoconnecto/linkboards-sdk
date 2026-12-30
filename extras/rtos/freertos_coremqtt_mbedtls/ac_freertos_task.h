/**
 * ac_freertos_task.h
 *
 * FreeRTOS + coreMQTT + mbedTLS client task interface for Autoconnecto.
 * Designed for STM32CubeIDE (STM32F4/F7/H7 + LwIP + FreeRTOS), NXP MCUXpresso,
 * TI SimpleLink, and FreeRTOS-Plus-TCP targets.
 */
#ifndef AC_FREERTOS_TASK_H
#define AC_FREERTOS_TASK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    double temperature_c;
    double humidity_pct;
    double voltage_v;
    double current_a;
    double active_power_kw;
} ac_telemetry_sample_t;

/**
 * Platform transport & hardware hooks injected by the board BSP (LwIP+mbedTLS,
 * FreeRTOS-Plus-TCP, or cellular UART socket bridge).
 */
typedef struct {
    const char *mqtt_host;          /* Default: "mqtt.autoconnecto.in" */
    uint16_t mqtt_port;             /* Default: 8883 */
    const char *device_token;       /* Optional if read_secure_token_cb is set */

    /* Optional Secure Element (ATECC608B / PKCS#11 / OTP) token reader */
    int (*read_secure_token_cb)(char *out_token, size_t out_size);

    /* TLS socket callbacks (wrap mbedTLS + LwIP netconn/sockets) */
    int (*tls_connect_cb)(void *net_ctx, const char *host, uint16_t port,
                          const char *ca_pem, size_t ca_pem_len);
    int32_t (*tls_recv_cb)(void *net_ctx, void *buf, size_t len);
    int32_t (*tls_send_cb)(void *net_ctx, const void *buf, size_t len);
    void (*tls_disconnect_cb)(void *net_ctx);
    void *net_ctx;

    /* Hardware actuator & diagnostics callbacks */
    bool (*apply_relay_cb)(uint8_t channel, bool state_on);
    bool (*apply_setpoint_cb)(double setpoint_c);
    void (*feed_watchdog_cb)(void);
    void (*request_reboot_cb)(uint32_t delay_ms);
} ac_freertos_config_t;

/**
 * Creates the background Autoconnecto FreeRTOS task and non-blocking telemetry
 * queue. Safe to call before or after vTaskStartScheduler().
 */
bool ac_freertos_start_task(const ac_freertos_config_t *cfg,
                            uint16_t stack_words,
                            uint32_t task_priority);

/**
 * Thread-safe, zero-blocking telemetry enqueue for sensor / Modbus RTU tasks.
 */
bool ac_freertos_enqueue_telemetry(const ac_telemetry_sample_t *sample,
                                   uint32_t wait_ms);

#ifdef __cplusplus
}
#endif

#endif /* AC_FREERTOS_TASK_H */

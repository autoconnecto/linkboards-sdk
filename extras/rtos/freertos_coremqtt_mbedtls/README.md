# FreeRTOS + `coreMQTT` + `mbedTLS` — Autoconnecto Reference

Zero-malloc ISO C99 FreeRTOS task connecting industrial Cortex-M microcontrollers (**STM32F4 / STM32F7 / STM32H7**, **NXP LPC / i.MX RT**, **TI SimpleLink**) to `mqtt.autoconnecto.in:8883` using **FreeRTOS** + **AWS `coreMQTT`** + **`mbedTLS`**.

## Architecture

```text
[Modbus RTU / ADC Task]  --(xQueueSend, 0 block)-->  [s_tel_queue (16 slots)]
                                                              |
                                                              v
[ac_mqtt FreeRTOS Task]  <--(MQTTS :8883 + ISRG PEM)-->  mqtt.autoconnecto.in
   |-- Publishes devices/{token}/telemetry
   |-- Subscribes devices/{token}/attributes/shared (retains & restores relays/setpoints)
   |-- Confirms applied state on devices/{token}/attributes/client
   `-- Subscribes devices/{token}/rpc/request/+ (8-slot QoS 1 deduplicated ACK)
```

## STM32CubeIDE / LwIP / mbedTLS Checklist

1. **Wall-Clock Time Before TLS:** Sync time via LwIP `sntp_init()` (or battery-backed RTC) before `tls_connect_cb` runs `mbedtls_ssl_handshake()`; otherwise X.509 validity checks on `ISRG Root X1/X2` will reject the certificate.
2. **SNI Hostname:** Always call `mbedtls_ssl_set_hostname(&ssl, "mqtt.autoconnecto.in")` so Nginx / EMQX TLS termination selects the right certificate.
3. **CA Certificate Length:** Pass `(const unsigned char *)AC_ISRG_ROOTS_PEM` and `sizeof(AC_ISRG_ROOTS_PEM)` (including the trailing `\0` byte required by `mbedtls_x509_crt_parse`).
4. **Recommended `mbedtls_config.h` Sizing:**
   - `MBEDTLS_SSL_IN_CONTENT_LEN` = `8192` (TLS handshake certificate chain)
   - `MBEDTLS_SSL_OUT_CONTENT_LEN` = `4096`
   - Task stack: `2048` words (`8 KB` on 32-bit Cortex-M) when `mbedTLS` runs inside the task.
5. **Hardware Secure Element (`ATECC608B` / `TPM`):** Provide `read_secure_token_cb` in `ac_freertos_config_t` so the device token is read from a locked hardware slot into static RAM at boot rather than hardcoded in flash.

## Verification Status

**Code review + static only — not board-verified** (`BOARD_VERIFY.md`).

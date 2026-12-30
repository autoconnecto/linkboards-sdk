# Autoconnecto RTOS Reference Suite (ISO C99 — Zero Malloc)

Production C99 reference firmware for connecting industrial microcontrollers and cellular modules running **FreeRTOS**, **Zephyr RTOS**, **Eclipse ThreadX (Azure RTOS NetX Duo)**, and **ESP-IDF (FreeRTOS)** to Autoconnecto without any Arduino or C++ runtime dependency.

> **Arduino Library Manager note:** This tree lives under `extras/rtos/` per the Arduino Library Specification so `src/` and `examples/*.ino` remain strictly compliant with `arduino-lint`.

---

## Directory Layout

| Path | Target RTOS & Network Stack | Capabilities Demonstrated |
|------|-----------------------------|---------------------------|
| [`core/`](./core/) | Any ISO C99 / RTOS target (`0` heap allocations) | Authoritative MQTT topic builders & classifier, 8-slot QoS 1 RPC deduplication ring, zero-malloc JSON extractors, Fleet Provisioning JSON builder, chunked HTTPS FOTA URL builder, dual ISRG Root X1+X2 PEM header (`autoconnecto_isrg_roots_c.h`), and host C99 unit tests |
| [`freertos_coremqtt_mbedtls/`](./freertos_coremqtt_mbedtls/) | **FreeRTOS** + `coreMQTT` + `mbedTLS` + LwIP / FreeRTOS-Plus-TCP (STM32F4/F7/H7 CubeIDE, NXP MCUXpresso, TI SimpleLink) | Non-blocking FreeRTOS `QueueHandle_t` telemetry pipeline, MQTTS `:8883` with ISRG CA verification + SNI, retained Shared Attribute power-cycle restore + Client Attribute confirmation, deduplicated QoS 1 RPCs, hardware watchdog hook, and `ATECC608B` / `PKCS#11` secure-element token slot hook |
| [`zephyr_mqtts_control/`](./zephyr_mqtts_control/) | **Zephyr RTOS v3.6+** (`net/mqtt.h` + `tls_credentials.h`) for Nordic nRF9160/nRF9151 LTE-M/NB-IoT, nRF7002/nRF52840, STM32 Ethernet, `native_sim` | Native `west build` project (`CMakeLists.txt` + `prj.conf`), MQTTS `:8883`, `zsock_poll` loop, telemetry timer, retained Shared Attribute sync + Client Attribute confirmation, and QoS 1 RPC execution |
| [`threadx_netxduo_mqtts/`](./threadx_netxduo_mqtts/) | **Eclipse ThreadX** + **NetX Duo** (`nxd_mqtt_client` + `nx_secure_tls`) for STM32H5/U5 (`X-CUBE-AZRTOS`), Renesas RA6M5, NXP i.MX RT1060 | `TX_THREAD` + `TX_QUEUE` telemetry pipeline, X.509 ISRG Root CA verification, Shared Attribute apply + Client Attribute echo, and deduplicated QoS 1 RPC responses |
| [`../esp-idf/control_rpc_ota_mqtt/`](../esp-idf/control_rpc_ota_mqtt/) | **ESP-IDF v5.x (FreeRTOS)** on ESP32 / ESP32-S3 / ESP32-C3 | Full bidirectional control (Shared -> hardware -> Client Attribute), deduplicated RPC commands, and **chunked HTTPS FOTA** (`/api/v1/{token}/firmware`) with streaming SHA-256 verification & rollback protection |

---

## Memory Footprint (`core/autoconnecto_rtos.c`)

- **Dynamic heap (`malloc` / `free`):** `0 bytes`
- **Code size (`.text` `-Os` RISC-V / ARM Thumb-2):** `~2.6 KB`
- **QoS 1 RPC deduplication cache (`ac_rtos_rpc_dedup_t`):** `1,928 bytes` static BSS / task context (configurable via `AC_RTOS_DEDUP_SLOTS`)

---

## Run the Host C99 Unit Tests

```bash
gcc -std=c99 -Wall -Wextra -Werror -pedantic \
  extras/rtos/core/autoconnecto_rtos.c \
  extras/rtos/core/test_autoconnecto_rtos.c \
  -lm -o test_autoconnecto_rtos
./test_autoconnecto_rtos
```

---

## Hardware Secure Element Integration (`ATECC608B` / `TPM 2.0` / `PSA Crypto`)

1. **First-Boot Factory Fleet Provisioning:** Store your workspace `provisionKey` (`apk_...`) and `provisionSecret` (`aps_...`) in a read-protected secure-element slot (or inject at factory test). Call `ac_rtos_build_provision_json(...)` and `POST https://api.autoconnecto.in/api/v1/devices/provision` with the MCU unique 96-bit UID (`STM32 UID_BASE`, `NRF_FICR->DEVICEID`, or `esp_efuse_mac_get_default`).
2. **Persist Per-Device Credential:** Write the returned `deviceToken` (or 16-byte CoAPS DTLS PSK) into a locked slot on the secure element or encrypted NVS/flash partition.
3. **Runtime TLS:** Pin `AC_ISRG_ROOTS_PEM` in read-only flash, ensure RTC / SNTP wall-clock time is synced before the TLS handshake, and verify server hostname `mqtt.autoconnecto.in` (`:8883`) or `api.autoconnecto.in` (`:443`).

---

## Verification Status

Per [`../../BOARD_VERIFY.md`](../../BOARD_VERIFY.md): **Code review + static only — not board-verified** on physical STM32 / nRF / ThreadX targets; core protocol framing and JSON/OTA/RPC state machines are verified via strict ISO C99 compilation and automated unit tests (`test_autoconnecto_rtos.c`).

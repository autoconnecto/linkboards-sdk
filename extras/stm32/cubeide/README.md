# STM32CubeIDE path (production STM32)

This guide is for teams shipping STM32 devices in production using:

- STM32CubeIDE / CubeMX
- LwIP (Ethernet / PPP / Wi‑Fi module integration)
- mbedTLS
- an embedded MQTT client

It is intentionally separate from the Arduino-core quick start (`../README.md`).

## Scope (v1)

- Prove TLS (HTTPS GET `/healthz`)
- Prove MQTTS connect to `mqtt.autoconnecto.in:8883` (token as username + clientId)
- Publish telemetry payload to `devices/{token}/telemetry`

## Key references

- MQTT topic contract: `../../contracts/MQTT_TOPICS.md`
- Payload contract: `../../contracts/PAYLOADS.md`
- TLS CA bundle: `../../raspberrypi/ca/isrg_roots.pem`

## Shipped RTOS C99 Reference Implementations

Production zero-malloc ISO C99 implementations for STM32CubeIDE / CubeMX now ship in [`../../rtos/`](../../rtos/README.md):

1. **FreeRTOS + `coreMQTT` + `mbedTLS` (STM32F4 / STM32F7 / STM32H7 + LwIP Ethernet or PPP):**
   - [`../../rtos/freertos_coremqtt_mbedtls/`](../../rtos/freertos_coremqtt_mbedtls/)
   - Non-blocking `QueueHandle_t` telemetry pipeline, MQTTS `:8883` with `AC_ISRG_ROOTS_PEM` + SNI, retained Shared Attribute restore + Client Attribute confirmation, QoS 1 deduplicated RPCs, hardware watchdog hook, and `ATECC608B` / `PKCS#11` secure-element token reader hook.
2. **Eclipse ThreadX + NetX Duo (STM32H5 / STM32U5 `X-CUBE-AZRTOS`):**
   - [`../../rtos/threadx_netxduo_mqtts/`](../../rtos/threadx_netxduo_mqtts/)
   - `TX_THREAD` + `TX_QUEUE` telemetry pipeline + `nxd_mqtt_client_secure_connect` on `:8883`.
3. **Zephyr RTOS (STM32 Nucleo Ethernet `nucleo_h743zi`, `nucleo_f429zi`, `stm32h573i_dk`):**
   - [`../../rtos/zephyr_mqtts_control/`](../../rtos/zephyr_mqtts_control/)


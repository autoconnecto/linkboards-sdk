# nRF52 / nRF91 (Zephyr RTOS) — Autoconnecto quick start

A complete standalone **Zephyr RTOS v3.6 / v3.7+** reference application (`CMakeLists.txt`, `prj.conf`, `src/main.c`) ships in:

- [`../../extras/rtos/zephyr_mqtts_control/`](../../extras/rtos/zephyr_mqtts_control/)
- Shared zero-malloc ISO C99 protocol core: [`../../extras/rtos/core/`](../../extras/rtos/core/)

Supports **Nordic nRF9160 / nRF9151 (LTE-M / NB-IoT)**, **nRF7002 DK / nRF52840**, and **STM32 Ethernet** with MQTTS `:8883` (`AC_ISRG_ROOTS_PEM`), periodic telemetry, retained Shared Attribute restore + Client Attribute confirmation, and QoS 1 deduplicated RPC execution.

## Why Zephyr for nRF52

- Consistent MQTT + TLS APIs
- Better portability than ad-hoc Arduino cores

## What to implement

1. TLS root trust:
   - Use `../..//raspberrypi/ca/isrg_roots.pem` as the CA bundle (convert to Zephyr credential storage format if needed).
2. MQTT connect:
   - host: `mqtt.autoconnecto.in`
   - port: `8883`
   - username: `{deviceToken}`
   - clientId: `{deviceToken}`
3. Publish telemetry:
   - topic: `devices/{token}/telemetry`
   - JSON payload (flat)
4. Subscribe shared attributes:
   - `devices/{token}/attributes/shared`
   - confirm via `devices/{token}/attributes/client`

## Contracts

- `../../contracts/MQTT_TOPICS.md`
- `../../contracts/PAYLOADS.md`


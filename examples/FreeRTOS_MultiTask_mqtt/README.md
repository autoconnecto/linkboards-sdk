# `FreeRTOS_MultiTask_mqtt` — Dual-Core ESP32 FreeRTOS Industrial Pattern

Demonstrates deterministic multi-tasking on ESP32 using FreeRTOS primitives alongside the zero-malloc ISO C99 protocol core (`<rtos/autoconnecto_rtos.h>`):

- **`vSensorSamplerTask` (Pinned to Core 1):** Samples inputs on a strict `vTaskDelayUntil` schedule and enqueues `TelemetrySample` structs into a 16-slot `QueueHandle_t` with zero network blocking (and bounded oldest-drop ring behavior during WAN outages).
- **`vCloudTransportTask` (Pinned to Core 0):** Drains `s_telQueue` over MQTTS/WSS, restores retained Shared Attributes (`channel1`, `channel2`, `setpoint_c`), confirms hardware state via Client Attributes, and publishes FreeRTOS stack high-water-mark diagnostics (`rtos_sensor_hwm_words`, `rtos_cloud_hwm_words`).
- **`SemaphoreHandle_t` Mutex + `ac_rtos_rpc_dedup_t`:** Thread-safe actuator updates across tasks and idempotent QoS 1 RPC deduplication (`ping`, `getStatus`, `set_channel_state`, `drop_network`).

For bare-RTOS C99 builds without Arduino (**STM32Cube FreeRTOS + `coreMQTT` + `mbedTLS`**, **Zephyr RTOS**, **Eclipse ThreadX + NetX Duo**, and **ESP-IDF v5 Control + RPC + Chunked FOTA**), see [`../../extras/rtos/`](../../extras/rtos/).

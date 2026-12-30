# `control_rpc_ota_mqtt` — Full ESP-IDF v5.x FreeRTOS Control, RPC & Chunked FOTA

Complete **ESP-IDF v5.x + FreeRTOS** project sharing [`../../rtos/core/autoconnecto_rtos.c`](../../rtos/core/autoconnecto_rtos.c):

- **Telemetry task (`ac_tel`):** Publishes periodic JSON telemetry on `devices/{token}/telemetry`.
- **Shared -> Client Attribute Confirmation:** Restores `channel1` (GPIO output) and `setpoint_c` on boot/update and echoes applied state to `devices/{token}/attributes/client`.
- **Deduplicated QoS 1 RPC:** Handles `set_channel_state` / `relay_set`, `ping`, `getStatus`, and `reboot` using `ac_rtos_rpc_dedup_t`.
- **Chunked HTTPS FOTA (`ac_ota`):** Downloads 4 KB slices from `GET https://api.autoconnecto.in/api/v1/{token}/firmware?title=...&version=...&size=4096&chunk=N`, verifies streaming SHA-256 against `fw_checksum`, flashes via `esp_ota_ops`, reports `DOWNLOADING -> DOWNLOADED -> VERIFIED -> UPDATING`, and marks the partition valid after post-reboot MQTTS reconnect (`esp_ota_mark_app_valid_cancel_rollback`).

## Build

```bash
cd extras/esp-idf/control_rpc_ota_mqtt
idf.py set-target esp32   # or esp32s3 / esp32c3 (with two-OTA partition table)
idf.py menuconfig         # Autoconnecto -> Wi-Fi + Device Token
idf.py build flash monitor
```

## Verification Status

**Code review + static only — not board-verified** (`BOARD_VERIFY.md`).

# Zephyr RTOS MQTTS Telemetry, Shared Attributes & RPC — Autoconnecto

Standalone **Zephyr RTOS v3.6 / v3.7+** project using Zephyr's native `net/mqtt.h` + `tls_credentials.h` and the zero-malloc [`../core/autoconnecto_rtos.c`](../core/autoconnecto_rtos.c) protocol core.

## Supported Boards

- **Nordic Cellular IoT:** `nrf9160dk/nrf9160/ns`, `nrf9151dk/nrf9151/ns` (LTE-M / NB-IoT; swap `CONFIG_MBEDTLS_BUILTIN` for modem socket offload `TLS_CREDENTIAL_CA_CERTIFICATE` sec-tag if offloading TLS to the nRF91 modem)
- **Nordic Wi-Fi / BLE Gateways:** `nrf7002dk/nrf5340/cpuapp`, `nrf52840dk/nrf52840` (with Ethernet/Wi-Fi shield)
- **STM32 Industrial Ethernet:** `nucleo_h743zi`, `nucleo_f429zi`, `stm32h573i_dk`
- **Linux Host Simulator:** `native_sim` (with Zephyr `net-setup.sh` TAP interface)

## Build & Flash (`west`)

Pass your device token via CMake compile definition (never commit live tokens to git):

```bash
west build -b nucleo_h743zi extras/rtos/zephyr_mqtts_control -- \
  -DCMAKE_C_FLAGS="-DCONFIG_AC_DEVICE_TOKEN=\\\"YOUR_DEVICE_TOKEN\\\""
west flash
```

## Verification Status

**Code review + static only — not board-verified** (`BOARD_VERIFY.md`).

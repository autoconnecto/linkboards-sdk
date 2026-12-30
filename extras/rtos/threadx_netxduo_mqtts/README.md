# Eclipse ThreadX + NetX Duo MQTTS — Autoconnecto Reference

Zero-malloc ISO C99 reference connecting **Eclipse ThreadX / Azure RTOS NetX Duo** microcontrollers (**STM32H5 / STM32U5 `X-CUBE-AZRTOS`**, **Renesas RA6M5 / Synergy**, **NXP i.MX RT1060**) to `mqtt.autoconnecto.in:8883`.

## Files Required in Your Build

1. `extras/rtos/core/autoconnecto_rtos.c` & `autoconnecto_rtos.h`
2. `extras/rtos/core/autoconnecto_isrg_roots_c.h`
3. `extras/rtos/threadx_netxduo_mqtts/ac_threadx_entry.c`

## Integration Steps

1. Initialize NetX Duo (`nx_system_initialize`), `nx_secure_tls_initialize()`, DHCP/Static IP (`NX_IP`), and `NX_DNS`.
2. Convert `ISRG Root X1` from `AC_ISRG_ROOTS_PEM` (or `raspberrypi/ca/isrg_roots.pem`) to DER via `openssl x509 -in isrg_root_x1.pem -outform der -out isrg_root_x1.der` and return the byte array from `ac_bsp_load_root_ca_der(...)` (NetX Duo `nx_secure_x509_certificate_initialize` expects DER bytes).
3. Ensure an accurate epoch timestamp callback is registered on the TLS session (`nx_secure_tls_session_time_function_set`) via NetX SNTP (`nxd_sntp_client`).
4. Call `ac_threadx_start(&ip_0, &pool_0, &dns_0)` after link-up.

## Verification Status

**Code review + static only — not board-verified** (`BOARD_VERIFY.md`).

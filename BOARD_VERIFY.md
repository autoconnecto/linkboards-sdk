# Board Verify — LinkBoards Hardware Gate (`B1`–`B9`)

**Goal:** Catch hardware transport, provisioning, relay/PWM control, RPC, and OTA faults internally before claiming device features are verified.

Static checks (`tsc`, Vite builds, Jest mocks, reading source) are **never** hardware proof.

---

## When This Gate Applies

Any change touching:
- `sdk/` (`<LinkBoardsSDK.h>`, ESP32/ESP8266/Pico W sketches, MicroPython, Python `linkboards.py`, OTA)
- `console/src/sketchGenerator.ts` or `backend/src/devices/device-ai-codegen.service.ts`
- Backend device paths (EMQX auth/ACL, MQTT telemetry/shared-attribute push, HTTPS `/api/v1/:token/*`, RPC, OTA chunk delivery, QR claims)
- Mobile or Console control & provisioning flows (`DeviceTilesScreen` BLE/SoftAP/QR, `DeviceControlBoard` writes/BLE Direct, Web Dashboard controls)

---

## Required Reporting Language

- Do **not** claim *"hardware verified"* or *"confirmed on board"* unless every applicable row `B1–B9` below is **Pass** on real silicon.
- When no physical board is attached locally, explicitly report:  
  **`Code review + static only — not board-verified (Blocked: founder no board)`**

---

## Hardware Verification Matrix (`B1`–`B9`)

Run against a physical ESP32 (`LinkBoards_QuickStart_mqtt.ino` or `LinkBoards_BLE_Provision_mqtt.ino`) connected to `mqtt.linkboards.in:8883` / `https://linkboards.in`:

| # | Check | Pass Evidence |
|---|---|---|
| **B1** | **UI → HTTP / BLE Route Trace** | Verified exact endpoint called by Mobile/Console widget (`POST /api/devices/:id/attributes` or `/attributes/shared` or BLE `beb5483e-...`). |
| **B2** | **MQTTS `:8883` Telemetry** | Serial shows TLS connect to `mqtt.linkboards.in:8883`; `temperature`, `voltage`, `pwm` stored & visible live on phone (`Free` plan interval ≥ 5 s; default sketch `6000 ms`). |
| **B3** | **Switch & Slider (`SHARED` → `CLIENT`)** | Toggle `ch1` Switch & drag `pwm` Slider in Mobile App → Serial logs attribute update → GPIO 2 toggles → `sendClientAttribute` echoes confirmation → UI reflects state. |
| **B4** | **Power-Cycle State Restore** | Reboot ESP32 → `requestSharedAttributes()` restores last `ch1` & `pwm` state automatically on reconnect. |
| **B5** | **BLE Wi-Fi Provisioning (`517` MTU)** | Hold `BOOT` (GPIO 0) 3s → advertises `LinkBoards-<HEX>` → Mobile `+ Add Device → BLE` writes SSID/pass/token (130+ bytes) → ESP32 saves NVS & connects to MQTTS. |
| **B6** | **Wi-Fi SoftAP Provisioning** | `LinkBoards_SoftAP_Provision_mqtt` starts `LinkBoards-Setup-<HEX>` → Mobile 2-step SoftAP wizard mints token on 4G/Wi-Fi then `POST http://192.168.4.1/provision` → board reboots onto Wi-Fi + MQTTS. |
| **B7** | **OTA Firmware Rollout** | Upload `.bin` in Console `/ota` → assign/rollout to ESP32 → chunked HTTPS download completes → SHA-256 verified → reboots into new `fw` version & marks partition valid. |
| **B8** | **Zero Committed Secrets** | Zero real Wi-Fi passwords, device tokens, or `.pyc` files in `sdk/`. |
| **B9** | **Router Outage Recovery** | Cut Wi-Fi AP for ~60 s and restore → `sdk.loop()` rejoins Wi-Fi and MQTTS `:8883` within ~60 s without manual reset. |

Mark rows **N/A** only when that surface was untouched by the change.

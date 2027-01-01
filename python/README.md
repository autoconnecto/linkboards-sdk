# LinkBoards Python SDK

Single-file Python 3.8+ SDK for Raspberry Pi, Linux, Windows, and edge gateways.

## Install

```bash
pip install paho-mqtt
```

*(If `paho-mqtt` is not installed, `send_telemetry()` automatically falls back to built-in HTTPS `POST /api/v1/{token}/telemetry` with zero external dependencies.)*

## Usage

Copy `linkboards.py` next to your script and run:

```bash
export LINKBOARDS_DEVICE_TOKEN="your-device-token"
python example.py
```

- **Broker:** `mqtt.linkboards.in:8883` (MQTTS TLS)
- **Topics:** `devices/{token}/telemetry`, `devices/{token}/attributes/shared`, `devices/{token}/attributes/client`, `devices/{token}/rpc/request/+`

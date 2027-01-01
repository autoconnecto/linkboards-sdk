# LinkBoards — Raspberry Pi & Linux SBC Examples

Python scripts for **Raspberry Pi 5 / 4 / 3 / Zero 2 W**, Orange Pi, Radxa ROCK, NVIDIA Jetson, BeagleBone, and Debian/Ubuntu gateways connecting to **`https://linkboards.in`** (`mqtts://mqtt.linkboards.in:8883`).

They share the **exact same human-readable telemetry keys, shared/client attributes, and RPC contract** (`devices/<DEVICE_TOKEN>/#`) as the `<LinkBoardsSDK.h>` C++ sketches so your Mobile Touch Canvas and Web Dashboards work identically across ESP32, Pico W, and Raspberry Pi.

---

## Fastest Start — Single-File `LinkBoards_RaspberryPi_QuickStart.py`

No virtual-env setup required to test — copy one file (or download it pre-filled with your Device Token from **Web Console → Devices → Inspect → Device Code → Raspberry Pi (`.py`)**):

```bash
pip3 install paho-mqtt gpiozero
export LINKBOARDS_DEVICE_TOKEN="YOUR_DEVICE_TOKEN"
python3 LinkBoards_RaspberryPi_QuickStart.py
```

What `LinkBoards_RaspberryPi_QuickStart.py` does out of the box:
1. Connects over verified **TLS 1.3 MQTTS (`mqtt.linkboards.in:8883`)** (with automatic zero-dependency `urllib.request` HTTPS fallback if `paho-mqtt` is absent).
2. Reads real Raspberry Pi SoC temperature from `/sys/class/thermal/thermal_zone0/temp` and publishes `temperature`, `cpu_temp_c`, and `pwm` every 6 seconds.
3. Subscribes to `devices/<TOKEN>/attributes/shared` and requests persisted cloud state on boot (`attributes/shared/request`), driving **BCM GPIO 17** (`ch1` relay) and **BCM GPIO 18** (`pwm` dimmer `0..100%`) via `gpiozero` and confirming `attributes/client`.
4. Responds to live two-way RPC commands (`devices/<TOKEN>/rpc/request/+`).

---

## Installable `linkboards` Python Package (`../python/`)

For multi-file gateway services or `systemd` daemons, install the local Python package:

```bash
cd sdk/python
python3 -m venv .venv
source .venv/bin/activate
pip install -e ".[gpio,dotenv]"
```

```python
from linkboards import LinkBoardsClient

client = LinkBoardsClient("YOUR_DEVICE_TOKEN", host="mqtt.linkboards.in", port=8883)
client.on_attribute(lambda attrs: print("Shared attributes:", attrs))
client.connect()
client.send_telemetry({"temperature": 42.6, "voltage": 5.08})
```

---

## Run on Boot (`systemd`)

Create `/etc/systemd/system/linkboards-rpi.service`:

```ini
[Unit]
Description=LinkBoards Raspberry Pi Telemetry & GPIO Agent
After=network-online.target
Wants=network-online.target

[Service]
Type=simple
Environment="LINKBOARDS_DEVICE_TOKEN=YOUR_DEVICE_TOKEN"
ExecStart=/usr/bin/python3 /opt/linkboards/LinkBoards_RaspberryPi_QuickStart.py
Restart=always
RestartSec=5

[Install]
WantedBy=multi-user.target
```

```bash
sudo systemctl daemon-reload
sudo systemctl enable --now linkboards-rpi.service
sudo journalctl -u linkboards-rpi.service -f
```

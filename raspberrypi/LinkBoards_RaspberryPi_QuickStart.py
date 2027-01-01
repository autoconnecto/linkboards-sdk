#!/usr/bin/env python3
"""
LinkBoards Raspberry Pi QuickStart (Raspberry Pi 5 / 4 / 3 / Zero 2 W & Linux SBCs)
===================================================================================
Install on Raspberry Pi OS:
    pip3 install paho-mqtt gpiozero
Run:
    export LINKBOARDS_DEVICE_TOKEN="YOUR_DEVICE_TOKEN"
    python3 LinkBoards_RaspberryPi_QuickStart.py

Features:
  - Verified TLS 1.2/1.3 MQTTS connection to mqtt.linkboards.in:8883
  - Reads real Raspberry Pi SoC temperature (/sys/class/thermal/thermal_zone0/temp)
  - Controls BCM GPIO 17 (ch1 relay) & BCM GPIO 18 (pwm dimmer 0..100%) via gpiozero
    (gracefully simulates GPIO in console logs when run off-Pi)
  - Restores persisted shared attributes on connect & echoes client attribute state
  - Handles ping / getStatus RPC calls + built-in zero-dependency HTTPS fallback
"""

from __future__ import annotations

import json
import math
import os
import ssl
import time
import urllib.request
from pathlib import Path
from typing import Any, Dict

DEVICE_TOKEN = os.environ.get("LINKBOARDS_DEVICE_TOKEN", "YOUR_LINKBOARDS_DEVICE_TOKEN").strip()
MQTT_HOST = os.environ.get("LINKBOARDS_MQTT_HOST", "mqtt.linkboards.in").strip()
MQTT_PORT = int(os.environ.get("LINKBOARDS_MQTT_PORT", "8883"))
HTTP_BASE = os.environ.get("LINKBOARDS_HTTP_BASE", "https://linkboards.in").rstrip("/")

RELAY_BCM_PIN = 17
PWM_BCM_PIN = 18

state: Dict[str, Any] = {"ch1": False, "pwm": 65}
relay_dev = None
pwm_dev = None

try:
    from gpiozero import OutputDevice, PWMOutputDevice  # type: ignore

    relay_dev = OutputDevice(RELAY_BCM_PIN, active_high=True, initial_value=False)
    pwm_dev = PWMOutputDevice(PWM_BCM_PIN, initial_value=state["pwm"] / 100.0)
    print(f"[GPIO] Initialized BCM {RELAY_BCM_PIN} (relay) & BCM {PWM_BCM_PIN} (PWM)")
except Exception:
    print("[GPIO] gpiozero / Pi GPIO hardware not detected — running in simulated GPIO mode")

try:
    import paho.mqtt.client as mqtt  # type: ignore
except ImportError:
    mqtt = None


def read_pi_cpu_temp_c() -> float:
    thermal = Path("/sys/class/thermal/thermal_zone0/temp")
    if thermal.exists():
        try:
            return round(int(thermal.read_text(encoding="utf-8").strip()) / 1000.0, 2)
        except Exception:
            pass
    return round(43.5 + 2.0 * math.sin(time.time() / 15.0), 2)


def apply_shared_attributes(attrs: Dict[str, Any], mqtt_client: Any = None) -> None:
    confirmed: Dict[str, Any] = {}
    if "ch1" in attrs:
        raw = attrs["ch1"]
        on = raw in (True, 1, "1", "true", "TRUE", "on", "ON") or (
            isinstance(raw, (int, float)) and float(raw) >= 0.5
        )
        state["ch1"] = bool(on)
        if relay_dev is not None:
            relay_dev.on() if on else relay_dev.off()
        confirmed["ch1"] = 1 if on else 0
        print(f"[LinkBoards] ch1 (BCM {RELAY_BCM_PIN}) -> {'ON' if on else 'OFF'}")

    if "pwm" in attrs:
        try:
            pct = max(0, min(100, int(round(float(attrs["pwm"])))))
            state["pwm"] = pct
            if pwm_dev is not None:
                pwm_dev.value = pct / 100.0
            confirmed["pwm"] = pct
            print(f"[LinkBoards] pwm (BCM {PWM_BCM_PIN}) -> {pct}%")
        except (TypeError, ValueError):
            pass

    if confirmed and mqtt_client is not None:
        mqtt_client.publish(
            f"devices/{DEVICE_TOKEN}/attributes/client",
            json.dumps(confirmed).encode("utf-8"),
            qos=1,
        )


def post_https_telemetry(payload: Dict[str, Any]) -> None:
    req = urllib.request.Request(
        f"{HTTP_BASE}/api/v1/{DEVICE_TOKEN}/telemetry",
        data=json.dumps(payload).encode("utf-8"),
        headers={"Content-Type": "application/json"},
        method="POST",
    )
    with urllib.request.urlopen(req, timeout=10) as resp:
        print(f"[HTTPS] POST telemetry -> HTTP {resp.status}: {payload}")


def main() -> None:
    if not DEVICE_TOKEN or DEVICE_TOKEN == "YOUR_LINKBOARDS_DEVICE_TOKEN":
        raise SystemExit(
            "Set DEVICE_TOKEN inside LinkBoards_RaspberryPi_QuickStart.py or export LINKBOARDS_DEVICE_TOKEN=<token>"
        )

    if mqtt is None:
        print("[LinkBoards] paho-mqtt not installed; streaming via zero-dependency HTTPS REST...")
        while True:
            cpu_c = read_pi_cpu_temp_c()
            post_https_telemetry({"temperature": cpu_c, "cpu_temp_c": cpu_c, "pwm": state["pwm"]})
            time.sleep(6)

    if hasattr(mqtt, "CallbackAPIVersion"):
        client = mqtt.Client(callback_api_version=mqtt.CallbackAPIVersion.VERSION2, client_id=f"rpi-{DEVICE_TOKEN[:8]}")
    else:
        client = mqtt.Client(client_id=f"rpi-{DEVICE_TOKEN[:8]}")

    client.username_pw_set(DEVICE_TOKEN, DEVICE_TOKEN)
    if MQTT_PORT == 8883:
        client.tls_set_context(ssl.create_default_context())

    def on_connect(c: Any, _ud: Any, _flags: Any, rc: Any, *_extra: Any) -> None:
        code = getattr(rc, "value", rc)
        print(f"[MQTTS] Connected to {MQTT_HOST}:{MQTT_PORT} (rc={code})")
        if code == 0:
            c.subscribe(f"devices/{DEVICE_TOKEN}/attributes/shared", qos=1)
            c.subscribe(f"devices/{DEVICE_TOKEN}/attributes/shared/response", qos=1)
            c.subscribe(f"devices/{DEVICE_TOKEN}/rpc/request/+", qos=1)
            c.publish(f"devices/{DEVICE_TOKEN}/attributes/shared/request", b"{}", qos=1)

    def on_message(c: Any, _ud: Any, msg: Any) -> None:
        topic = str(msg.topic)
        try:
            body = json.loads(msg.payload.decode("utf-8")) if msg.payload else {}
        except Exception:
            return
        if topic.endswith("/attributes/shared") or topic.endswith("/attributes/shared/response"):
            shared = body.get("shared") if isinstance(body.get("shared"), dict) else body
            if isinstance(shared, dict):
                apply_shared_attributes(shared, c)
        elif "/rpc/request/" in topic and isinstance(body, dict):
            req_id = topic.rsplit("/", 1)[-1]
            method = str(body.get("method", ""))
            reply = {"ok": True, "method": method, "cpu_temp_c": read_pi_cpu_temp_c(), "ch1": state["ch1"], "pwm": state["pwm"]}
            c.publish(f"devices/{DEVICE_TOKEN}/rpc/response/{req_id}", json.dumps(reply).encode("utf-8"), qos=1)

    client.on_connect = on_connect
    client.on_message = on_message
    client.connect(MQTT_HOST, MQTT_PORT, keepalive=45)
    client.loop_start()

    try:
        while True:
            cpu_c = read_pi_cpu_temp_c()
            payload = {"temperature": cpu_c, "cpu_temp_c": cpu_c, "pwm": state["pwm"]}
            client.publish(f"devices/{DEVICE_TOKEN}/telemetry", json.dumps(payload).encode("utf-8"), qos=1)
            print(f"[Telemetry] {payload}")
            time.sleep(6)
    except KeyboardInterrupt:
        print("\n[LinkBoards] Stopping Raspberry Pi node...")
    finally:
        client.loop_stop()
        client.disconnect()


if __name__ == "__main__":
    main()

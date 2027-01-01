"""
LinkBoards Python SDK (Raspberry Pi, Linux, Windows, Edge Gateways).

Supports:
  - MQTTS (port 8883, TLS) / MQTT (port 1883) via `paho-mqtt`
  - Built-in zero-dependency HTTPS telemetry fallback (`urllib.request`)
"""

from __future__ import annotations

import json
import ssl
import threading
import urllib.request
from typing import Any, Callable, Dict, Optional

try:
    import paho.mqtt.client as mqtt  # type: ignore
except ImportError:  # pragma: no cover - optional for HTTPS-only usage
    mqtt = None


class LinkBoardsClient:
    """MQTT + HTTPS client for LinkBoards IoT devices."""

    def __init__(
        self,
        device_token: str,
        host: str = "mqtt.linkboards.in",
        port: int = 8883,
        use_tls: bool = True,
        http_base_url: str = "https://linkboards.in",
    ) -> None:
        if not device_token or not str(device_token).strip():
            raise ValueError("device_token is required")
        self.token = str(device_token).strip()
        self.host = host
        self.port = int(port)
        self.use_tls = bool(use_tls)
        self.http_base_url = http_base_url.rstrip("/")

        self._attr_handlers: list[Callable[[Dict[str, Any]], None]] = []
        self._rpc_handlers: list[Callable[[str, str, Any], Any]] = []
        self._connected = threading.Event()
        self._client = None

        if mqtt is not None:
            # Support both paho-mqtt v1.x and v2.x CallbackAPIVersion
            if hasattr(mqtt, "CallbackAPIVersion"):
                self._client = mqtt.Client(
                    callback_api_version=mqtt.CallbackAPIVersion.VERSION2,
                    client_id=self.token,
                )
            else:
                self._client = mqtt.Client(client_id=self.token)

            self._client.username_pw_set(self.token, "")
            if self.use_tls:
                ctx = ssl.create_default_context()
                self._client.tls_set_context(ctx)

            self._client.on_connect = self._on_connect
            self._client.on_disconnect = self._on_disconnect
            self._client.on_message = self._on_message

    # ---- Topic helpers (authoritative LinkBoards contract) ----
    @property
    def topic_telemetry(self) -> str:
        return f"devices/{self.token}/telemetry"

    @property
    def topic_client_attrs(self) -> str:
        return f"devices/{self.token}/attributes/client"

    @property
    def topic_shared_attrs(self) -> str:
        return f"devices/{self.token}/attributes/shared"

    @property
    def topic_shared_attrs_req(self) -> str:
        return f"devices/{self.token}/attributes/shared/request"

    @property
    def topic_shared_attrs_resp(self) -> str:
        return f"devices/{self.token}/attributes/shared/response"

    @property
    def topic_rpc_request_sub(self) -> str:
        return f"devices/{self.token}/rpc/request/+"

    def topic_rpc_response(self, request_id: str) -> str:
        return f"devices/{self.token}/rpc/response/{request_id}"

    # ---- Callbacks ----
    def on_attribute(self, handler: Callable[[Dict[str, Any]], None]) -> None:
        """Register callback invoked with dict of shared attribute updates."""
        self._attr_handlers.append(handler)

    def on_rpc(self, handler: Callable[[str, str, Any], Any]) -> None:
        """Register callback(request_id, method, params) -> optional response dict."""
        self._rpc_handlers.append(handler)

    def _on_connect(self, client: Any, userdata: Any, flags: Any, rc: Any, *args: Any) -> None:
        code = getattr(rc, "value", rc)
        if code == 0:
            self._connected.set()
            client.subscribe(self.topic_shared_attrs, qos=1)
            client.subscribe(self.topic_shared_attrs_resp, qos=1)
            client.subscribe(self.topic_rpc_request_sub, qos=1)
            client.publish(self.topic_shared_attrs_req, b"{}", qos=1)

    def _on_disconnect(self, client: Any, userdata: Any, *args: Any) -> None:
        self._connected.clear()

    def _on_message(self, client: Any, userdata: Any, msg: Any) -> None:
        topic = str(getattr(msg, "topic", ""))
        raw = getattr(msg, "payload", b"")
        try:
            payload = json.loads(raw.decode("utf-8")) if raw else {}
        except Exception:
            return

        if topic in (self.topic_shared_attrs, self.topic_shared_attrs_resp) and isinstance(payload, dict):
            attrs = payload.get("shared") if isinstance(payload.get("shared"), dict) else payload
            for fn in self._attr_handlers:
                fn(attrs)
        elif "/rpc/request/" in topic and isinstance(payload, dict):
            req_id = topic.rsplit("/", 1)[-1]
            method = str(payload.get("method", ""))
            params = payload.get("params")
            for fn in self._rpc_handlers:
                result = fn(req_id, method, params)
                if result is not None:
                    self.send_rpc_response(req_id, result)

    # ---- Lifecycle & Publish ----
    def connect(self, timeout: float = 10.0) -> None:
        if self._client is None:
            raise RuntimeError("paho-mqtt is not installed. Run: pip install paho-mqtt")
        self._client.connect(self.host, self.port, keepalive=60)
        self._client.loop_start()
        if not self._connected.wait(timeout=timeout):
            raise TimeoutError(f"Timed out connecting to {self.host}:{self.port}")

    def loop_start(self) -> None:
        if self._client is not None:
            self._client.loop_start()

    def disconnect(self) -> None:
        if self._client is not None:
            self._client.loop_stop()
            self._client.disconnect()
        self._connected.clear()

    def send_telemetry(self, data: Dict[str, Any], use_http_fallback: bool = True) -> None:
        """Publish telemetry via MQTT if connected, otherwise via HTTPS POST."""
        body = json.dumps(data).encode("utf-8")
        if self._client is not None and self._connected.is_set():
            self._client.publish(self.topic_telemetry, body, qos=1)
            return
        if not use_http_fallback:
            raise RuntimeError("MQTT client is not connected")
        req = urllib.request.Request(
            f"{self.http_base_url}/api/v1/{self.token}/telemetry",
            data=body,
            headers={"Content-Type": "application/json"},
            method="POST",
        )
        with urllib.request.urlopen(req, timeout=10) as resp:
            if resp.status >= 400:
                raise RuntimeError(f"HTTP telemetry failed: {resp.status}")

    def request_shared_attributes(self) -> None:
        if self._client is None or not self._connected.is_set():
            raise RuntimeError("MQTT client is not connected")
        self._client.publish(self.topic_shared_attrs_req, b"{}", qos=1)

    def send_client_attributes(self, attrs: Dict[str, Any]) -> None:
        if self._client is None or not self._connected.is_set():
            raise RuntimeError("MQTT client is not connected")
        self._client.publish(self.topic_client_attrs, json.dumps(attrs).encode("utf-8"), qos=1)

    def send_rpc_response(self, request_id: str, result: Any) -> None:
        if self._client is None or not self._connected.is_set():
            return
        payload = result if isinstance(result, dict) else {"result": result}
        self._client.publish(
            self.topic_rpc_response(request_id),
            json.dumps(payload).encode("utf-8"),
            qos=1,
        )

"""
LinkBoards MicroPython SDK (ESP32, ESP8266, Raspberry Pi Pico W).

Requires standard MicroPython `umqtt.simple` (`mip.install("umqtt.simple")`).
Defaults to MQTTS TLS on port 8883 (`mqtt.linkboards.in`).
"""

import ujson
from umqtt.simple import MQTTClient


class LinkBoardsClient:
    def __init__(
        self,
        device_token,
        host="mqtt.linkboards.in",
        port=8883,
        ssl=True,
        keepalive=60,
    ):
        self.token = str(device_token).strip()
        self.host = host
        self.port = int(port)
        self.ssl = bool(ssl)
        self._attr_cb = None
        self._rpc_cb = None

        self.topic_telemetry = "devices/{}/telemetry".format(self.token)
        self.topic_client_attrs = "devices/{}/attributes/client".format(self.token)
        self.topic_shared_attrs = "devices/{}/attributes/shared".format(self.token)
        self.topic_shared_req = "devices/{}/attributes/shared/request".format(self.token)
        self.topic_shared_resp = "devices/{}/attributes/shared/response".format(self.token)
        self.topic_rpc_sub = "devices/{}/rpc/request/+".format(self.token)
        self.topic_rpc_resp_prefix = "devices/{}/rpc/response/".format(self.token)

        try:
            self.mqtt = MQTTClient(
                client_id=self.token,
                server=self.host,
                port=self.port,
                user=self.token,
                password="",
                keepalive=keepalive,
                ssl=self.ssl,
                ssl_params={"server_hostname": self.host} if self.ssl else {},
            )
        except TypeError:
            self.mqtt = MQTTClient(
                client_id=self.token,
                server=self.host,
                port=self.port,
                user=self.token,
                password="",
                keepalive=keepalive,
                ssl=self.ssl,
            )
        self.mqtt.set_callback(self._on_msg)

    def on_attribute(self, fn):
        self._attr_cb = fn

    def on_rpc(self, fn):
        self._rpc_cb = fn

    def _on_msg(self, topic_b, payload_b):
        topic = topic_b.decode("utf-8") if isinstance(topic_b, bytes) else str(topic_b)
        try:
            data = ujson.loads(payload_b)
        except Exception:
            return

        if topic in (self.topic_shared_attrs, self.topic_shared_resp) and isinstance(data, dict):
            attrs = data.get("shared") if isinstance(data.get("shared"), dict) else data
            if self._attr_cb:
                self._attr_cb(attrs)
        elif "/rpc/request/" in topic and isinstance(data, dict):
            req_id = topic.rsplit("/", 1)[-1]
            if self._rpc_cb:
                res = self._rpc_cb(req_id, data.get("method", ""), data.get("params"))
                if res is not None:
                    self.mqtt.publish(self.topic_rpc_resp_prefix + req_id, ujson.dumps(res))

    def connect(self):
        self.mqtt.connect()
        self.mqtt.subscribe(self.topic_shared_attrs)
        self.mqtt.subscribe(self.topic_shared_resp)
        self.mqtt.subscribe(self.topic_rpc_sub)
        self.request_shared_attributes()

    def request_shared_attributes(self):
        self.mqtt.publish(self.topic_shared_req, b"{}")

    def check_msg(self):
        self.mqtt.check_msg()

    def send_telemetry(self, data):
        self.mqtt.publish(self.topic_telemetry, ujson.dumps(data))

    def send_client_attributes(self, attrs):
        self.mqtt.publish(self.topic_client_attrs, ujson.dumps(attrs))

    def disconnect(self):
        self.mqtt.disconnect()

import time
import network
from machine import Pin
from linkboards_mp import LinkBoardsClient

WIFI_SSID = "YOUR_WIFI_SSID"
WIFI_PASS = "YOUR_WIFI_PASSWORD"
DEVICE_TOKEN = "YOUR_DEVICE_TOKEN"

RELAY_PIN = Pin(2, Pin.OUT)

wlan = network.WLAN(network.STA_IF)
wlan.active(True)
wlan.connect(WIFI_SSID, WIFI_PASS)
while not wlan.isconnected():
    time.sleep(0.5)
print("WiFi connected:", wlan.ifconfig()[0])

client = LinkBoardsClient(DEVICE_TOKEN, host="mqtt.linkboards.in", port=8883, ssl=True)


def on_attr(attrs):
    print("Shared attrs:", attrs)
    if "ch1" in attrs:
        state = bool(attrs["ch1"])
        RELAY_PIN.value(1 if state else 0)
        client.send_client_attributes({"ch1": state})


client.on_attribute(on_attr)
client.connect()
print("Connected to LinkBoards over MQTTS")

last_send = 0
while True:
    client.check_msg()
    now = time.ticks_ms()
    if time.ticks_diff(now, last_send) >= 6000:
        client.send_telemetry({"temperature": 26.4, "voltage": 230.0})
        last_send = now
    time.sleep(0.1)

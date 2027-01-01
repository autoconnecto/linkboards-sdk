import os
import time
from linkboards import LinkBoardsClient

DEVICE_TOKEN = os.environ.get("LINKBOARDS_DEVICE_TOKEN", "YOUR_DEVICE_TOKEN")

client = LinkBoardsClient(DEVICE_TOKEN)


def handle_attributes(attrs: dict) -> None:
    print("[ATTR]", attrs)
    if "ch1" in attrs:
        state = bool(attrs["ch1"])
        print(f"Relay ch1 -> {'ON' if state else 'OFF'}")
        client.send_client_attributes({"ch1": state})


def handle_rpc(request_id: str, method: str, params) -> dict:
    print(f"[RPC] id={request_id} method={method} params={params}")
    return {"ok": True, "method": method}


client.on_attribute(handle_attributes)
client.on_rpc(handle_rpc)
client.connect()

try:
    temp = 25.0
    while True:
        client.send_telemetry({"temperature": round(temp, 2), "voltage": 230.1})
        print(f"[TEL] Sent temperature={temp:.2f}")
        temp = 25.0 if temp > 32.0 else temp + 0.5
        time.sleep(5)
except KeyboardInterrupt:
    client.disconnect()

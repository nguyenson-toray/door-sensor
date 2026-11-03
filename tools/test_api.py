"""
Test gửi dữ liệu cảm biến cửa đến ERPNext server.
Mô phỏng hành vi board thật — nhấn Enter để đổi trạng thái cửa.

Cách dùng:
    python tools/test_api.py
"""

import urllib.request
import ssl
import json
import time

SERVER = "https://erp.tiqn.com.vn:8888"
API_PATH = "/api/method/customize_erpnext.network.door.sensor.report"
API_KEY = "46d9bf496565703"
API_SECRET = "7552574c40980e2"
DOOR_ID = "production_canteen"

ctx = ssl.create_default_context()
ctx.check_hostname = False
ctx.verify_mode = ssl.CERT_NONE


def send(state, event):
    body = json.dumps({
        "door_id": DOOR_ID,
        "state": state,
        "event": event,
        "age_ms": 0,
        "rssi": -50,
        "ip": "10.0.1.99",
        "fw": "1.0.0"
    })

    url = SERVER + API_PATH
    req = urllib.request.Request(url, data=body.encode(), method="POST")
    req.add_header("Content-Type", "application/json")
    req.add_header("Authorization", f"token {API_KEY}:{API_SECRET}")

    try:
        with urllib.request.urlopen(req, context=ctx, timeout=10) as resp:
            result = resp.read().decode()
            print(f"  => {resp.status} {result}")
    except urllib.error.HTTPError as e:
        print(f"  => HTTP {e.code} {e.read().decode()[:200]}")
    except Exception as e:
        print(f"  => ERROR: {e}")


state = "closed"
print(f"Door sensor test — {SERVER}")
print(f"Door ID: {DOOR_ID}")
print()

print(f"[boot] state={state}")
send(state, "boot")
print()
print("Nhan Enter de doi trang thai cua, Ctrl+C de thoat.")
print()

try:
    while True:
        input(f"  Cua dang [{state}] — nhan Enter de doi...")
        state = "open" if state == "closed" else "closed"
        print(f"[change] state={state}")
        send(state, "change")
except (KeyboardInterrupt, EOFError):
    print("\nDone.")

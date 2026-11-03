"""Máy chủ giả lập API door_control để chạy thử với Wokwi hoặc board thật.

Chạy:  python tools/mock_server.py
Mô phỏng Wokwi gọi tới: http://host.wokwi.internal:8000
Board thật gọi tới:     http://<IP máy tính>:8000
"""
import json
from datetime import datetime
from http.server import BaseHTTPRequestHandler, HTTPServer

API_PATH = "/api/method/customize_erpnext.network.door.sensor.report"


class Handler(BaseHTTPRequestHandler):
    def do_POST(self):
        length = int(self.headers.get("Content-Length", 0))
        raw = self.rfile.read(length).decode("utf-8", "replace")
        ok = self.path == API_PATH
        try:
            data = json.loads(raw)
        except ValueError:
            data, ok = raw, False
        stamp = datetime.now().strftime("%H:%M:%S")
        auth = self.headers.get("Authorization", "(khong co)")
        print(f"[{stamp}] {self.path}  auth={auth[:20]}...  {data}")

        self.send_response(200 if ok else 404)
        self.send_header("Content-Type", "application/json")
        self.end_headers()
        self.wfile.write(json.dumps({"message": {"ok": ok}}).encode())

    def log_message(self, *args):
        pass


if __name__ == "__main__":
    print(f"Mock door_control dang chay tai http://0.0.0.0:8000{API_PATH}")
    HTTPServer(("0.0.0.0", 8000), Handler).serve_forever()

"""
HTTP-to-HTTPS proxy cho Wokwi simulator.
ESP32 gửi HTTP đến proxy → proxy forward HTTPS đến ERPNext.

Cách dùng:
    python tools/proxy.py
"""

import http.server
import urllib.request
import ssl

TARGET = "https://erp.tiqn.com.vn:8888"
PORT = 8000

ctx = ssl.create_default_context()
ctx.check_hostname = False
ctx.verify_mode = ssl.CERT_NONE


class Handler(http.server.BaseHTTPRequestHandler):
    def do_POST(self):
        length = int(self.headers.get("Content-Length", 0))
        body = self.rfile.read(length) if length else b""

        url = TARGET + self.path
        print(f"\n=> POST {url}")
        print(f"   {body.decode(errors='replace')}")

        req = urllib.request.Request(url, data=body, method="POST")
        for h in ["Content-Type", "Authorization"]:
            v = self.headers.get(h)
            if v:
                req.add_header(h, v)

        try:
            with urllib.request.urlopen(req, context=ctx, timeout=10) as resp:
                resp_body = resp.read()
                print(f"<= {resp.status} {resp_body.decode(errors='replace')[:200]}")
                self.send_response(resp.status)
                self.send_header("Content-Type", resp.headers.get("Content-Type", "application/json"))
                self.end_headers()
                self.wfile.write(resp_body)
        except urllib.error.HTTPError as e:
            resp_body = e.read()
            print(f"<= {e.code} {resp_body.decode(errors='replace')[:200]}")
            self.send_response(e.code)
            self.end_headers()
            self.wfile.write(resp_body)
        except Exception as e:
            print(f"<= ERROR: {e}")
            self.send_response(502)
            self.end_headers()
            self.wfile.write(str(e).encode())

    def log_message(self, format, *args):
        pass  # suppress default access log


if __name__ == "__main__":
    server = http.server.HTTPServer(("0.0.0.0", PORT), Handler)
    print(f"Proxy: 0.0.0.0:{PORT} -> {TARGET}")
    print("Waiting for ESP32 requests...\n")
    try:
        server.serve_forever()
    except KeyboardInterrupt:
        print("\nStopped.")

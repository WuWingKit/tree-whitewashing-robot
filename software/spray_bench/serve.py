"""Serve the spray bench UI locally and forward only its data and commands."""
import argparse
from http.client import HTTPConnection, HTTPException
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import json
import webbrowser

LISTEN = "127.0.0.1"
PORT = 8765
ORIGIN = f"http://{LISTEN}:{PORT}"
VEHICLE = "192.168.4.1"
PAGE = Path(__file__).with_name("index.html")
ASSETS = {"/bench.js": "text/javascript; charset=utf-8", "/bench.css": "text/css; charset=utf-8",
          "/wheel_status.js": "text/javascript; charset=utf-8",
          "/limits.html": "text/html; charset=utf-8", "/limits.js": "text/javascript; charset=utf-8"}


class Handler(BaseHTTPRequestHandler):
    def respond(self, status, body, content_type):
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("X-Frame-Options", "DENY")
        self.end_headers()
        try:
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def error(self, status, message):
        self.respond(status, json.dumps({"error": message}).encode(), "application/json")

    def forward(self, body=None):
        headers = {"X-Tree-Bench": "1"}
        if body is not None:
            headers["Content-Type"] = "application/x-www-form-urlencoded"
        conn = HTTPConnection(VEHICLE, timeout=0.6)
        try:
            conn.request(self.command, self.path, body, headers)
            result = conn.getresponse()
            response = result.read(4097)
            if len(response) > 4096 or "application/json" not in result.getheader("Content-Type", ""):
                self.error(502, "车端返回了非预期数据")
                return
            if result.status == 404:
                self.error(503, "请更新 ESP32 和 STM32 的喷涂台架固件")
                return
            self.respond(result.status, response, "application/json")
        except (OSError, HTTPException):
            self.error(503, "无法连接车端，请确认已连接 TreeRobotTest 热点")
        finally:
            conn.close()

    def do_GET(self):
        if self.headers.get("Host") != f"{LISTEN}:{PORT}":
            self.error(403, "本地访问地址无效")
        elif self.path == "/":
            self.respond(200, PAGE.read_bytes(), "text/html; charset=utf-8")
        elif self.path in ASSETS:
            self.respond(200, PAGE.with_name(self.path[1:]).read_bytes(), ASSETS[self.path])
        elif self.path == "/api/spray":
            self.forward()
        else:
            self.error(404, "地址不存在")

    def do_POST(self):
        if (self.headers.get("Host") != f"{LISTEN}:{PORT}" or
                self.headers.get("Origin") != ORIGIN or
                self.headers.get("X-Tree-Bench") != "1"):
            self.error(403, "请从本机台架页面操作")
            return
        if self.path not in ("/api/spray", "/api/stop"):
            self.error(404, "地址不存在")
            return
        length = self.headers.get("Content-Length", "")
        if not length.isascii() or not length.isdigit() or len(length) > 3 or int(length) > 150:
            self.error(400, "请求长度无效")
            return
        self.forward(self.rfile.read(int(length)))

    def log_request(self, code="-", size="-"):
        if not str(code).startswith("2"):
            super().log_request(code, size)


if __name__ == "__main__":
    options = argparse.ArgumentParser(description=__doc__)
    options.add_argument("--no-browser", action="store_true")
    args = options.parse_args()
    with ThreadingHTTPServer((LISTEN, PORT), Handler) as server:
        print(f"喷涂台架 {ORIGIN}")
        if not args.no_browser:
            webbrowser.open(ORIGIN)
        server.serve_forever()

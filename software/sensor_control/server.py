"""Loopback-only dashboard. Mutations require an unguessable same-origin token."""
import argparse
from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
import json
from pathlib import Path
import secrets
from urllib.parse import urlparse
from .runtime import App


def make_server(app,port=8765):
    token=secrets.token_urlsafe(24)
    html=Path(__file__).with_name("dashboard.html").read_text(encoding="utf-8").replace("__LOCAL_TOKEN__",token)
    class Handler(BaseHTTPRequestHandler):
        def log_message(self,*args): pass
        def send(self,code,body,kind="application/json; charset=utf-8"):
            if not isinstance(body,bytes): body=json.dumps(body,ensure_ascii=False).encode("utf-8")
            try:
                self.send_response(code);self.send_header("Content-Type",kind)
                self.send_header("Cache-Control","no-store");self.send_header("Content-Length",str(len(body)))
                self.send_header("X-Content-Type-Options","nosniff");self.end_headers();self.wfile.write(body)
            except (BrokenPipeError,ConnectionResetError,ConnectionAbortedError): pass
        def local(self):
            allowed={f"127.0.0.1:{self.server.server_port}",f"localhost:{self.server.server_port}"}
            if self.headers.get("Host") not in allowed: return False
            origin=self.headers.get("Origin")
            return not origin or origin in {"http://"+v for v in allowed}
        def do_GET(self):
            if not self.local(): self.send(403,{"error":"loopback origin required"});return
            path=urlparse(self.path).path
            if path=="/": self.send(200,html.encode("utf-8"),"text/html; charset=utf-8")
            elif path=="/api/status": self.send(200,app.snapshot())
            elif path=="/api/config": self.send(200,app.config())
            elif path in ("/preview/front.jpg","/preview/work.jpg"):
                role=path.split("/")[-1].split(".")[0]
                with app.lock: image=app.previews.get(role)
                if image: self.send(200,image,"image/jpeg")
                else: self.send(404,{"error":"no image"})
            else: self.send(404,{"error":"not found"})
        def do_POST(self):
            if not self.local() or self.headers.get("X-Local-Token")!=token:
                self.send(403,{"error":"same-origin control token required"});return
            try:
                size=int(self.headers.get("Content-Length","0"))
                if size<0 or size>32768: raise ValueError("request too large")
                body=json.loads(self.rfile.read(size))
                if self.path!="/api/command" or not isinstance(body,dict): raise ValueError("invalid command")
                self.send(200,app.command(body["action"],body.get("payload")))
            except (ValueError,KeyError,TypeError) as exc: self.send(400,{"error":str(exc)})
            except Exception as exc:
                app.control.stop();app.event("request_error",str(exc));self.send(503,{"error":str(exc)})
    return ThreadingHTTPServer(("127.0.0.1",port),Handler)


def main():
    parser=argparse.ArgumentParser(description="Observe/calibrate the LAN tree robot; motion requires explicit calibration and UI start")
    parser.add_argument("--config",type=Path);parser.add_argument("--output",type=Path)
    parser.add_argument("--port",type=int,default=8765);parser.add_argument("--connect",action="store_true",help="start read-only observation immediately")
    args=parser.parse_args();app=App(args.config,args.output);server=make_server(app,args.port)
    app.start_workers();app.connected=args.connect
    print(f"Open http://127.0.0.1:{server.server_port}/ ; default: observation, no arm or motion")
    try: server.serve_forever(poll_interval=.2)
    except KeyboardInterrupt: pass
    finally: app.close();server.server_close()


if __name__=="__main__": main()

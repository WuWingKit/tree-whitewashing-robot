"""LAN transport. Motion heartbeat is isolated from image processing and polling."""
import json
import threading
import time
from urllib.request import build_opener, ProxyHandler, Request
from urllib.parse import urlencode, urlparse


class RobotHTTP:
    def __init__(self,url):
        self.url=url.rstrip("/")
        self.image_url=self.url.rsplit(":",1)[0] if urlparse(self.url).port else self.url
        self.image_url+=":81"

    def request(self,path,params=None,timeout=.2):
        data=None if params is None else urlencode(params).encode("ascii")
        # A desktop/global proxy must never intercept the robot's local network.
        opener=build_opener(ProxyHandler({}))
        req=Request(self.url+path,data=data,headers={"Cache-Control":"no-store"})
        with opener.open(req,timeout=timeout) as response:
            return json.loads(response.read(256*1024).decode("utf-8"))

    def image(self,id):
        before=time.monotonic()
        with build_opener(ProxyHandler({})).open(self.image_url+"/camera.jpg?"+urlencode({"id":id}),timeout=.6) as response:
            data=response.read(100*1024)
            if len(data)>60*1024: raise ValueError("oversize camera image")
            seq=response.headers.get("X-Frame-Seq");age=response.headers.get("X-Frame-Age-Ms")
            if seq is None or age is None: raise ValueError("frame sequence/age headers required for control")
            elapsed=time.monotonic()-before
            return data,int(seq),time.monotonic()-int(age)/1000-elapsed


class ControlSession:
    def __init__(self,http):
        self.http=http;self.lock=threading.RLock();self.token=0;self.seq=0
        self.drive=(0,0);self.mixer=0;self.error="";self.shutdown=threading.Event()
        self.supervised=False;self.intent_at=time.monotonic()
        self.thread=threading.Thread(target=self._heartbeat,name="robot-heartbeat",daemon=True)
        self.thread.start()

    def arm(self):
        with self.lock:
            if self.token: raise ValueError("already armed")
            self.drive=(0,0);self.mixer=0;self.error="";self.seq=0
            reply=self.http.request("/api/arm",{},timeout=.15);self.token=int(reply["token"])
            # First zero heartbeat preserves the existing arm handshake.
            try: self._drive()
            except Exception:
                self.stop();raise

    def _next(self): self.seq+=1;return self.seq

    def _drive(self):
        self.http.request("/api/drive",{"token":self.token,"seq":self._next(),"left":self.drive[0],"right":self.drive[1],"mixer":self.mixer,"pump":0},timeout=.12)

    def desired(self,left,right,supervised=False,mixer=0):
        with self.lock:
            if not self.token and (left or right or mixer): raise ValueError("control session not armed")
            self.drive=(int(left),int(right))
            self.mixer=int(bool(mixer))
            self.supervised=supervised;self.intent_at=time.monotonic()

    def command(self,path,params):
        with self.lock:
            if not self.token: raise ValueError("control session lost")
            return self.http.request(path,{**params,"token":self.token,"seq":self._next()},timeout=.12)

    def stop(self,force=False):
        with self.lock:
            owned=bool(self.token or self.supervised or self.drive!=(0,0) or self.mixer)
            self.drive=(0,0);self.mixer=0;self.token=0
            self.supervised=False
            if force or owned:
                try: self.http.request("/api/stop",{},timeout=.15)
                except Exception: pass  # The firmware's independent leases also expire.

    def _heartbeat(self):
        while not self.shutdown.wait(.06):
            with self.lock:
                if not self.token: continue
                if self.supervised and time.monotonic()-self.intent_at>.2:
                    self.error="supervisor heartbeat expired";self.stop();continue
                try: self._drive()
                except Exception as exc:
                    self.error=str(exc);self.drive=(0,0);self.mixer=0;self.token=0
                    try: self.http.request("/api/stop",{},timeout=.12)
                    except Exception: pass

    def close(self): self.stop();self.shutdown.set();self.thread.join(timeout=1)

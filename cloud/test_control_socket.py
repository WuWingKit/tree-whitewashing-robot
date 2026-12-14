"""Loopback only. No production credentials, robot or public ports."""
import json
import threading
import time
import unittest

from simple_websocket import Client
from werkzeug.security import generate_password_hash
from werkzeug.serving import make_server, WSGIRequestHandler

from cloud.robot_server import create_app


class Quiet(WSGIRequestHandler):
    def log_request(self, *args, **kwargs):
        pass


class SocketTest(unittest.TestCase):
    origin = 'https://example.test'
    auth = {'Authorization': 'Bearer ' + 'x' * 32}

    def setUp(self):
        app = create_app(dict(ROBOT_ORIGIN=self.origin, ROBOT_OPERATOR='user',
                              ROBOT_DEVICE_TOKEN='x'*32, ROBOT_SESSION_KEY='k'*32,
                              ROBOT_PASSWORD_HASH=generate_password_hash('pass')))
        server = make_server('127.0.0.1', 0, app, threaded=True, request_handler=Quiet)
        threading.Thread(target=server.serve_forever, kwargs={'poll_interval': .025}, daemon=True).start()
        self.addCleanup(server.server_close)
        self.addCleanup(server.shutdown)
        self.base = f'ws://127.0.0.1:{server.server_port}/api/v1/ws/'
        self.http = app.test_client()
        login = self.post('login', dict(username='user', password='pass'))
        self.headers = {'Cookie': login.headers['Set-Cookie'].split(';')[0], 'Origin': self.origin}
        self.report()
        self.assertTrue(self.http.get('/api/v1/device/command?ws=1', headers=self.auth).json['ws'])
        self.post('camera', dict(port=1))
        self.http.post('/api/v1/device/frame/1', data=b'\xff\xd8jpeg\xff\xd9', headers=self.auth)
        self.assertNotIn('ws', self.http.get('/api/v1/device/command?ws=1', headers=self.auth).json)

    def report(self, **values):
        self.http.post('/api/v1/device/telemetry', headers=self.auth, json=dict(
            stm32_online=True, local_enable=True, estop=False, boot_id=7, **values))

    def post(self, path, data):
        return self.http.post('/api/v1/'+path, json=data, base_url=self.origin, headers={'Origin': self.origin})

    def state(self):
        return self.http.get('/api/v1/state', base_url=self.origin).json

    def connect(self, path, headers):
        ws = Client.connect(self.base+path, headers=headers)
        def cleanup():
            try:
                if ws.connected:
                    ws.close()
            except OSError as exc:
                # On Windows the reader can close the socket between check and send.
                if getattr(exc, 'winerror', None) != 10038:
                    raise
        self.addCleanup(cleanup)
        return ws

    def start(self):
        self.car = self.connect('device', self.auth)
        self.car.send(b'1')
        self.assertEqual(json.loads(self.car.receive(timeout=1))['echo'], 1)
        self.web = self.connect('operator', self.headers)
        link = json.loads(self.web.receive(timeout=1))['link']
        grant = self.post('operator/arm', dict(link=link)).json
        self.msg = dict(grant=grant['grant'], seq=1, stamp=grant['stamp'], left=0, right=0, mixer=0, pump=0)
        self.report(armed=True, control_grant=grant['grant'])

    def wait_lock(self, cause):
        for _ in range(50):
            state = self.state()
            if not state['lease_owned']:
                break
            time.sleep(.01)
        self.assertFalse(state['lease_owned'])
        self.assertEqual(state['last_lock']['reason'], cause)

    def test_pipeline_and_release(self):
        self.start()
        self.assertEqual(self.state()['device_transport'], 'wss')
        self.assertEqual(self.post('operator/command', self.msg).status_code, 409)
        self.assertEqual(self.http.get('/api/v1/device/command', headers=self.auth).status_code, 409)
        for seq in range(1, 4):
            self.web.send(json.dumps(dict(self.msg, seq=seq, left=80, right=80)))
        for seq in range(1, 4):
            ack = json.loads(self.web.receive(timeout=1))
            self.assertEqual((ack['seq'], ack['code']), (seq, 204))
        self.car.send(b'2')
        r = json.loads(self.car.receive(timeout=1))
        self.assertEqual((r['seq'], r['left'], r['echo']), (3, 80, 2))
        self.web.send(json.dumps(dict(self.msg, seq=4)))
        self.assertEqual(json.loads(self.web.receive(timeout=1))['code'], 204)
        self.car.send(b'3')
        self.assertEqual(json.loads(self.car.receive(timeout=1))['left'], 0)
        self.web.close()
        self.wait_lock('operator_disconnected')
        self.car.send(b'4')
        self.assertEqual(json.loads(self.car.receive(timeout=1))['grant'], 0)

    def test_stale_and_replay(self):
        self.start()
        self.web.send(json.dumps(dict(self.msg, left=50, stamp=self.msg['stamp']-500)))
        self.assertEqual(json.loads(self.web.receive(timeout=1))['code'], 409)
        self.wait_lock('input_stale')
        self.assertEqual(self.post('operator/command', self.msg).status_code, 409)

    def test_device_loss(self):
        self.start()
        self.car.close()
        self.wait_lock('device_disconnected')
        self.assertEqual(self.http.get('/api/v1/device/command', headers=self.auth).json['grant'], 0)

    def test_lan_has_priority(self):
        self.start()
        self.report(lan_control=True)
        self.wait_lock('lan_control')
        self.assertEqual(self.post('operator/arm', {}).status_code, 409)
        self.car.send(b'2')
        sample = json.loads(self.car.receive(timeout=1))
        self.assertEqual((sample['grant'],sample['camera']), (0,0))

    def test_input_timeout_without_disconnect(self):
        self.start()
        self.web.send(json.dumps(dict(self.msg, left=50)))
        self.assertEqual(json.loads(self.web.receive(timeout=1))['code'], 204)
        time.sleep(.28)
        self.wait_lock('input_timeout')
        self.assertGreaterEqual(self.state()['last_lock']['input_gap_ms'], 250)
        self.car.send(b'2')
        self.assertEqual(json.loads(self.car.receive(timeout=1))['grant'], 0)

    def test_new_boot_invalidates_grant(self):
        self.start()
        self.http.post('/api/v1/device/telemetry', headers=self.auth, json=dict(
            stm32_online=True, local_enable=True, estop=False, boot_id=8))
        self.wait_lock('device_reboot')

    def test_auth_and_origin(self):
        for role, headers, status in [('device', {}, 401), ('operator', {'Origin':self.origin}, 401),
                                      ('operator', dict(self.headers, Origin='https://invalid.test'), 403)]:
            r = self.http.get('/api/v1/ws/'+role, headers=dict(headers, Upgrade='websocket', Connection='Upgrade'))
            self.assertEqual(r.status_code, status)

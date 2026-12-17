import struct
import io
import json
import tempfile
import unittest
import zlib
from unittest.mock import patch

from werkzeug.security import generate_password_hash

from cloud.robot_server import create_app


class RobotServerTest(unittest.TestCase):
    origin = 'https://robot.example.test'
    browser_headers = {'Origin': origin}
    device_headers = {'Authorization': 'Bearer ' + 'd' * 32}
    frame = b'\xff\xd8test-jpeg\xff\xd9'

    def setUp(self):
        archive = tempfile.TemporaryDirectory()
        self.addCleanup(archive.cleanup)
        self.now = 500.0
        timer = patch('cloud.robot_server.time.monotonic', lambda: self.now)
        timer.start()
        self.addCleanup(timer.stop)
        app = create_app(dict(ROBOT_ORIGIN=self.origin, ROBOT_DEVICE_TOKEN='d' * 32, ROBOT_FILM_DIR=archive.name,
                              ROBOT_SESSION_KEY='s' * 32, ROBOT_OPERATOR='tester',
                              ROBOT_PASSWORD_HASH=generate_password_hash('test-password')))
        self.browser = app.test_client()
        self.device = app.test_client()
        self.login()

    def test_films(self):
        key = '1797500000000'
        path = '/api/v1/films'
        video = b'\x1aE\xdf\xa3' + bytes(70000)
        rows = [dict(ms=0, kind='start', id=int(key)), dict(ms=10, kind='state', state={'servo':1500}),
                dict(ms=20, kind='frame', slot=0), dict(ms=30, kind='frame', slot=1),
                dict(ms=40, kind='end', frames=[1, 1])]
        data = '\n'.join(map(json.dumps, rows)).encode()

        def upload(log=data, headers=None):
            return self.browser.post(path, base_url=self.origin,
                headers=self.browser_headers if headers is None else headers,
                data={'video': (io.BytesIO(video), key+'.webm'), 'log': (io.BytesIO(log), key+'.jsonl')})
        self.assertEqual(self.device.get(path, base_url=self.origin).status_code, 401)
        self.assertEqual(upload(headers={'Origin':'https://other.invalid'}).status_code, 403)
        self.assertEqual(upload(b'{}').status_code, 422)
        self.assertEqual(upload(data.replace(b'"ms": 40', b'"ms": 1')).status_code, 422)
        self.assertEqual(self.read('/films').json, [])
        self.assertEqual(upload().status_code, 201)
        self.assertEqual(upload().status_code, 409)
        self.assertEqual(self.read('/films').json[0]['frames'], [1, 1])
        for ext, expected in [('webm', video), ('jsonl', data)]:
            relative = '/films/'+key+'/'+ext
            self.assertEqual(self.device.get('/api/v1'+relative, base_url=self.origin).status_code, 401)
            with self.read(relative) as reply:
                self.assertEqual(reply.data, expected)

    def login(self):
        response = self.post('/login', dict(username='tester', password='test-password'))
        self.assertEqual(response.status_code, 200)
        self.assertIn('Secure', response.headers['Set-Cookie'])

    def post(self, path, body=None):
        return self.browser.post('/api/v1' + path, base_url=self.origin,
                                 json=body, headers=self.browser_headers)

    def read(self, path):
        return self.browser.get('/api/v1' + path, base_url=self.origin)

    def device_poll(self):
        return self.device.get('/api/v1/device/command', headers=self.device_headers).json

    def report(self, enabled=True, estop=False, **fields):
        result = self.device.post('/api/v1/device/telemetry', headers=self.device_headers,
                                  json=dict(local_enable=enabled, stm32_online=True, estop=estop,
                                            actuator_test=dict(protocol='zp10s-finite-v1', slide=True, slide_hold=True, servo=True, servo_hold=True, mode=0),
                                            **fields))
        self.assertEqual(result.status_code, 204)

    def put_frame(self, port):
        result = self.device.post(f'/api/v1/device/frame/{port}', headers=self.device_headers,
                                  data=self.frame, content_type='image/jpeg')
        self.assertEqual(result.status_code, 204)

    def online(self):
        self.report()
        self.post('/camera', dict(port=1))
        self.device_poll()
        self.put_frame(1)

    def arm(self):
        response = self.post('/operator/arm', {})
        self.assertEqual(response.status_code, 200)
        return response.json['grant']

    def test_field_observation_and_age(self):
        page = self.browser.get('/spray-bench/field.html', base_url=self.origin)
        self.assertIn(b'data-cloud="true"',page.data)
        for name in ['field.css','field.js']:
            with self.browser.get('/spray-bench/'+name, base_url=self.origin) as asset:
                self.assertEqual(asset.status_code,200)
        check = lambda: self.post('/camera',dict(check=True,port=1)).status_code
        self.assertEqual(check(),409)
        self.device_poll()
        self.report(armed=False,boot_id=8)
        self.assertEqual(check(),204)
        def upload(age):
            return self.device.post('/api/v1/device/frame/1', headers={**self.device_headers,'X-Source-Age-Ms':age},
                                    data=self.frame,content_type='image/jpeg').status_code
        self.assertEqual(upload('-1'),400)
        self.assertEqual(upload('5000'),204)
        self.assertEqual(self.read('/frame/1').status_code,204)
        self.assertEqual(upload('100'),204)
        first = self.read('/frame/1').headers
        self.assertGreaterEqual(int(first['X-Robot-Frame-Age-Ms']),99)
        self.assertEqual(upload('300'),204)
        self.assertEqual(self.read('/frame/1').headers['X-Robot-Frame-Id'],first['X-Robot-Frame-Id'])
        self.report(armed=False,boot_id=9)
        self.assertEqual(self.read('/frame/1').status_code,204)
        self.arm()
        self.put_frame(1)
        self.assertEqual(check(),409)

    def drive(self, grant, seq, left=0, right=0, **kwargs):
        return self.post('/operator/command', dict(grant=grant, seq=seq, left=left, right=right,
                                                   pump=0, mixer=0, **kwargs))

    def bench_report(self, boot=31, **fields):
        self.report(boot_id=boot, armed=False, cloud_ota=True, spray_cloud=True,
                    spray=dict(available=True, config=17, state=0), **fields)

    def bench_reply(self, path, data, expected_op, after_poll=None):
        def accept(_):
            polled = self.device_poll()
            self.assertEqual(polled['grant'], 0)
            offer = polled['spray']
            self.assertEqual(offer['op'], expected_op)
            self.assertGreater(offer['ttl_ms'], 0)
            if after_poll:
                after_poll()
            self.bench_report(spray_receipt=dict(id=offer['id'], code=202, seq=451))
        with patch('cloud.robot_server.time.sleep', accept):
            return self.post(path, data)

    def test_bench_and_console_report_wheel_mode_and_hide_stale_feedback(self):
        self.device_poll()
        wheels = dict(reported=True, mode=2, cps=[85, 86, 83, 84], fault_mask=4)
        self.bench_report(encoders=wheels)
        self.assertEqual(self.read('/state').json['telemetry']['encoders'], wheels)
        self.assertEqual(self.read('/spray').json['encoders'], wheels)
        with self.device.get('/wheel_status.js') as asset:
            self.assertEqual(asset.status_code, 200)
            self.assertIn(b'renderWheelPID', asset.data)
        self.now += 3
        self.assertNotIn('encoders', self.read('/state').json['telemetry'])
        self.assertNotIn('encoders', self.read('/spray').json)

    def test_accepts_only_configured_operator_origins(self):
        alias = 'https://robot.qiannian.online'
        app = create_app(dict(ROBOT_ORIGIN=self.origin, ROBOT_OPERATOR_ORIGINS=alias,
                              ROBOT_DEVICE_TOKEN='d' * 32, ROBOT_SESSION_KEY='s' * 32,
                              ROBOT_OPERATOR='tester', ROBOT_PASSWORD_HASH=generate_password_hash('test-password')))
        for origin, expected in ((self.origin, 200), (alias, 200), ('https://unknown.example.test', 403)):
            client = app.test_client()
            response = client.post('/api/v1/login', base_url=origin, headers={'Origin': origin},
                                   json=dict(username='tester', password='test-password'))
            self.assertEqual(response.status_code, expected)

    def test_cloud_bench_requires_login_supported_firmware_and_origin(self):
        self.assertEqual(self.browser.get('/spray-bench/',base_url=self.origin).status_code, 200)
        with self.browser.get('/spray-bench/bench.js',base_url=self.origin) as script:
            self.assertEqual(script.status_code, 200)
        self.assertEqual(self.device.get('/api/v1/spray',base_url=self.origin).status_code, 401)
        self.assertEqual(self.device.get('/spray-bench/',base_url=self.origin).status_code, 302)
        self.assertEqual(self.browser.post('/api/v1/spray',base_url=self.origin,
                                          json=dict(op=1,arg=0)).status_code, 403)
        self.device_poll()
        self.report(boot_id=31, armed=False)
        self.assertEqual(self.post('/spray',dict(op=1,arg=0)).status_code, 503)
        self.assertFalse(self.read('/spray').json['supported'])

    def test_cloud_bench_lease_receipt_stop_and_expiry(self):
        self.online()
        self.bench_report()
        def blocked():
            self.assertEqual(self.post('/operator/arm', {}).status_code, 409)
            self.assertFalse(self.read('/operator/ota').json['can_upload'])
        claimed = self.bench_reply('/spray',dict(op=1,arg=0),1,blocked)
        self.assertEqual(claimed.status_code, 202)
        self.assertEqual(claimed.json['seq'], 451)
        key = claimed.json['token']
        self.assertEqual(self.post('/spray',dict(op=2,arg=0,token=key+1,seq=2)).status_code, 409)
        self.assertEqual(self.post('/spray',dict(op=14,arg=40,token=key,seq=2)).status_code, 400)
        self.assertEqual(self.bench_reply('/spray',dict(op=5,arg=40,token=key,seq=2),5).status_code, 202)
        self.assertEqual(self.post('/spray',dict(op=2,arg=0,token=key,seq=3)).status_code, 200)
        self.assertEqual(self.bench_reply('/spray/stop',{},0).status_code, 202)
        self.assertNotIn('spray',self.device_poll())
        self.assertEqual(self.post('/spray',dict(op=2,arg=0,token=key,seq=4)).status_code, 409)
        old = self.bench_reply('/spray',dict(op=1,arg=0),1).json['token']
        self.now += 3
        self.bench_report()
        self.assertNotIn('spray',self.device_poll())
        self.assertEqual(self.post('/spray',dict(op=5,arg=40,token=old,seq=2)).status_code, 409)

    def test_full_cycle_rate(self):
        self.online()
        self.bench_report()
        key = self.bench_reply('/spray', dict(op=1,arg=0),1).json['token']
        for op in (18,19):
            self.assertEqual(self.post('/spray',dict(op=op,arg=7201,token=key,seq=op)).status_code,400)
            self.assertEqual(self.bench_reply('/spray',dict(op=op,arg=7200,token=key,seq=op),op).status_code,202)

    def test_slide_limit_page_and_calibration_commands(self):
        with self.browser.get('/spray-bench/limits.html', base_url=self.origin) as response:
            self.assertEqual(response.status_code, 200)
            self.assertIn(b'data-cloud="true"', response.data)
            self.assertIn(b'limits.js', response.data)
        self.assertEqual(self.device.get('/spray-bench/limits.html', base_url=self.origin).status_code, 401)
        self.online()
        self.bench_report()
        key = self.bench_reply('/spray', dict(op=1,arg=0), 1).json['token']
        for seq, (op, arg) in enumerate(((20,0),(21,50),(21,75),(21,100),(22,0)), 1):
            result = self.bench_reply('/spray',dict(op=op,arg=arg,token=key,seq=seq),op)
            self.assertEqual(result.status_code, 202)
        for op, arg in ((20,3600),(21,0),(21,60),(21,101),(22,1)):
            self.assertEqual(self.post('/spray',dict(op=op,arg=arg,token=key,seq=10)).status_code, 400)

    def test_cloud_bench_does_not_deliver_delayed_commands_after_reboot(self):
        self.online()
        self.bench_report()
        claim = self.bench_reply('/spray',dict(op=1,arg=0),1)
        def reboot(_):
            self.bench_report(boot=32)
            self.now += 2.2
            self.assertNotIn('spray',self.device_poll())
        with patch('cloud.robot_server.time.sleep',reboot):
            result = self.post('/spray',dict(op=18,arg=1200,token=claim.json['token'],seq=2))
        self.assertEqual(result.status_code, 504)
        self.assertNotIn('spray',self.device_poll())

    def test_start_requires_fresh_video_and_local_authorization(self):
        self.assertFalse(self.read('/state').json['device_online'])
        self.assertEqual(self.post('/operator/arm', {}).status_code, 409)
        self.online()
        self.report(enabled=False)
        self.assertEqual(self.post('/operator/arm', {}).status_code, 409)
        self.report()
        self.assertEqual(self.read('/frame/1').data, self.frame)
        self.assertGreater(self.arm(), 0)

    def test_reboot_requires_new_cloud_grant_and_lan_excludes_cloud(self):
        self.online()
        self.report(boot_id=31)
        self.put_frame(1)
        old_grant = self.arm()
        self.assertEqual(self.device_poll()['boot_id'],31)
        self.assertEqual(self.drive(old_grant,1,100,100).status_code,204)
        self.report(boot_id=32)
        self.assertEqual(self.device_poll()['grant'],0)
        self.assertEqual(self.drive(old_grant,2,100,100).status_code,409)
        self.report(boot_id=32,lan_control=True)
        self.assertEqual(self.read('/state').json['control_blocker'],'lan_control')
        self.assertEqual(self.post('/operator/arm',{}).status_code,409)
        self.report(boot_id=32,lan_control=False)
        self.put_frame(1)
        self.assertNotEqual(self.arm(),old_grant)
        self.assertEqual(self.device_poll()['boot_id'],32)

    def test_drive_cap_depends_on_device_firmware(self):
        self.online()
        grant=self.arm()
        self.assertEqual(self.read('/state').json['drive_max_duty'],200)
        self.assertEqual(self.drive(grant,1,-350,350).status_code,400)
        self.report(drive_max_duty=350)
        self.assertEqual(self.read('/state').json['drive_max_duty'],350)
        self.assertEqual(self.drive(grant,1,-350,350).status_code,204)
        command=self.device_poll()
        self.assertEqual((command['left'],command['right']),(-350,350))
        self.assertEqual(self.drive(grant,2,-351,351).status_code,400)
        self.report(drive_max_duty=600)
        self.assertEqual(self.read('/state').json['drive_max_duty'],600)
        self.assertEqual(self.drive(grant,2,-600,600).status_code,204)
        command=self.device_poll()
        self.assertEqual((command['left'],command['right']),(-600,600))
        self.assertEqual(self.drive(grant,3,-601,601).status_code,400)
        self.report(drive_max_duty=1000)
        self.assertEqual(self.read('/state').json['drive_max_duty'],200)

    def test_readiness_reports_exact_blocker_and_diagnostics_are_read_only(self):
        route = '/api/v1/device/diagnostics'
        self.assertEqual(self.device.get(route).status_code, 401)
        self.assertEqual(self.device.get(route, headers=self.device_headers).json['control_blocker'], 'command_offline')
        self.assertEqual(self.device.get(route, headers=self.device_headers).json['control_blocker'], 'command_offline')
        self.device_poll()
        self.assertEqual(self.read('/state').json['control_blocker'], 'telemetry_offline')
        self.report(enabled=False)
        self.assertEqual(self.read('/state').json['control_blocker'], 'local_authorization')
        self.report()
        self.assertIsNone(self.read('/state').json['control_blocker'])
        self.put_frame(1)
        self.assertIsNone(self.read('/state').json['control_blocker'])
        self.report(estop=True)
        self.assertEqual(self.read('/state').json['control_blocker'], 'estop')

    def test_spray_interlock_does_not_prevent_bench_reentry(self):
        self.online()
        self.report(spray=dict(owner=False,state=9))
        self.assertEqual(self.read('/state').json['control_blocker'], 'spray_active')
        self.report(spray=dict(owner=True,state=0))
        self.assertEqual(self.read('/state').json['control_blocker'], 'spray_active')
        self.report(spray=dict(owner=False,state=0))
        self.assertIsNone(self.read('/state').json['control_blocker'])
        self.bench_report(spray_owns_control=True)
        self.assertEqual(self.read('/state').json['control_blocker'], 'spray_active')
        self.assertEqual(self.post('/operator/arm', {}).status_code, 409)
        self.assertEqual(self.bench_reply('/spray',dict(op=1,arg=0),1).status_code, 202)

    def test_watchdog_reboot_invalidates_grant_and_does_not_rearm(self):
        self.online()
        self.report(boot_id=10)
        self.put_frame(1)
        grant=self.arm()
        first=self.device_poll()
        self.assertEqual((first['grant'],first.get('left',0),first.get('right',0)),(grant,0,0))
        self.assertFalse(self.read('/state').json['vehicle_confirmed'])
        self.report(boot_id=10, armed=True, control_grant=grant)
        self.assertTrue(self.read('/state').json['vehicle_confirmed'])
        diag=dict(previous_valid=True,previous_stage=3,pc=0x40001234,cpu=1)
        self.report(boot_id=11,reset_reason=5,control_diag=diag)
        self.assertEqual(self.device_poll()['grant'],0)
        self.assertEqual(self.drive(grant,1).status_code,409)
        info=self.device.get('/api/v1/device/diagnostics',headers=self.device_headers).json
        self.assertEqual((info['reset_reason'],info['control_diag']),(5,diag))
        self.assertNotIn('grant',info)
        self.report(boot_id=11,reset_reason=5,control_diag=diag)
        warnings=[text for _,text,_ in self.read('/state').json['events'] if '看门狗' in text]
        self.assertEqual(len(warnings),1)
        self.assertIn('等待 STM32 确认',warnings[0])

    def test_ota_locks_control_and_checks_authorization_image_and_completion(self):
        self.online()
        data = dict(local_enable=True, stm32_online=True, estop=False, armed=False, cloud_ota=True)
        self.assertEqual(self.device.post('/api/v1/device/telemetry', json=data, headers=self.device_headers).status_code, 204)
        self.assertTrue(self.read('/operator/ota').json['can_upload'])
        image = bytearray(70000)
        image[:2] = b'\xe9\x03'
        image[12:14] = b'\x09\x00'
        image[32:36] = b'\x32\x54\xcd\xab'
        marker = b'TREE_ROBOT_S3_RC_OTA_V1'
        image[100:100 + len(marker)] = marker
        cloud_marker = b'TREE_V42_ESP32_CLOUD_OTA_V1'
        def submit():
            return self.browser.post('/api/v1/operator/ota', base_url=self.origin,
                                     data=bytes(image), content_type='application/octet-stream', headers=self.browser_headers)
        self.assertEqual(submit().status_code, 400)
        image[200:200 + len(cloud_marker)] = cloud_marker
        self.arm()
        self.assertEqual(submit().status_code, 409)
        self.post('/operator/stop')
        self.assertEqual(submit().status_code, 202)
        self.assertEqual(self.read('/state').json['control_blocker'], 'ota_active')
        self.assertEqual(self.post('/operator/arm', {}).status_code, 409)
        job = self.device_poll()['ota']
        url = '/api/v1/device/ota/' + job['id']
        self.assertEqual(self.device.get(url).status_code, 401)
        self.assertEqual(self.device.get(url, headers=self.device_headers).data, bytes(image))
        self.assertEqual(self.device.post(url, json={'phase':'confirmed'}, headers=self.device_headers).status_code, 409)
        for phase in ('rebooting', 'confirmed'):
            self.assertEqual(self.device.post(url, json={'phase':phase}, headers=self.device_headers).status_code, 204)
        self.assertEqual(self.read('/operator/ota').json['phase'], 'confirmed')
        self.assertEqual(self.device.get(url, headers=self.device_headers).status_code, 404)

    def test_stm32_ota_requires_loader_and_validates_both_slots(self):
        self.online()
        def app(base):
            data = bytearray(2200)
            struct.pack_into('<2I', data, 0, 0x20010000, base + 0x301)
            return data
        a, b = app(0x08020000), app(0x08040000)
        package = struct.pack('<8s4I', b'TRSTM42\0', len(a), zlib.crc32(a), len(b), zlib.crc32(b)) + a + b
        route = '/api/v1/operator/ota'
        def upload(image, client=None):
            return (client or self.browser).post(route, base_url=self.origin, data=image,
                          headers=self.browser_headers, content_type='application/octet-stream')
        self.report(cloud_ota=True, armed=False)
        self.assertEqual(upload(package, self.device).status_code, 401)
        self.assertEqual(upload(package).status_code, 409)
        self.report(cloud_ota=True, armed=False, stm32_ota=True, stm32_slot=1, stm32_generation=1)
        self.assertTrue(self.read('/operator/ota').json['stm32_can_upload'])
        bad = package[:-1] + b'X'
        self.assertEqual(upload(bad).status_code, 400)
        self.assertEqual(upload(package).status_code, 202)
        self.assertEqual(self.device_poll()['ota']['target'], 'stm32')
        self.assertEqual(self.read('/operator/ota').json['target'], 'stm32')

    def test_drive_release_and_expiry(self):
        self.online()
        grant = self.arm()
        self.assertEqual(self.drive(grant, 1, 150, -150).status_code, 204)
        self.assertEqual(self.device_poll()['right'], -150)
        self.assertEqual(self.drive(grant, 1, 100, 100).status_code, 409)
        self.assertEqual(self.drive(grant, 2).status_code, 204)
        self.assertEqual(self.device_poll()['left'], 0)
        self.now += 0.26
        self.assertEqual(self.device_poll()['grant'], grant)
        self.assertEqual(self.drive(grant, 3, 100, 100).status_code, 204)
        self.now += 0.26
        self.assertEqual(self.device_poll()['grant'], 0)
        self.assertEqual(self.drive(grant, 4, 100, 100).status_code, 409)

    def test_estop_camera_switch_and_frame_isolation(self):
        self.online()
        self.arm()
        self.report(estop=True)
        self.assertEqual(self.device_poll()['grant'], 0)
        self.report()
        grant = self.arm()
        self.assertEqual(self.post('/camera', dict(port=2)).status_code, 204)
        self.assertEqual(self.device_poll()['grant'], grant)
        self.assertEqual(self.read('/frame/1').status_code, 204)
        self.assertEqual(self.read('/frame/2').status_code, 204)
        self.put_frame(2)
        for seq in range(1, 19):
            self.now += .1
            self.assertEqual(self.drive(grant, seq, 50, 50).status_code, 204)
            self.assertEqual(self.device_poll()['grant'], grant)
        self.assertEqual(self.read('/frame/2').status_code, 204)
        self.now += .3
        self.assertEqual(self.device_poll()['grant'], 0)
        self.assertEqual(self.read('/state').json['last_lock']['reason'],'input_timeout')

    def test_no_camera_grant_and_delayed_stop(self):
        self.report()
        self.device_poll()
        grant = self.arm()
        self.assertEqual(self.device_poll()['camera'],0)
        self.post('/operator/stop',dict(grant=grant,reason='window_blur'))
        self.assertEqual(self.read('/state').json['last_lock']['reason'],'window_blur')
        newer = self.arm()
        self.post('/operator/stop',dict(grant=grant))
        self.assertEqual(self.device_poll()['grant'],newer)
        self.now += 1.51
        self.assertEqual(self.read('/frame/2').status_code, 204)
        self.assertEqual(self.device_poll()['grant'], 0)

    def test_mixer_revision_and_reboot(self):
        send=lambda rev,on:self.post('/operator/mixer',dict(on=on,rev=rev)).status_code
        report=lambda boot,rev,on:self.report(boot_id=boot, upper=dict(
            mixer_independent=True,mixer_rev=rev,mixer_output=on))
        self.online()
        self.assertEqual(send(1,False),409)
        report(42,1,True)
        self.assertEqual(send(1,False),202)
        self.assertEqual(self.device_poll()['mix_on'],0)
        report(42,2,False)
        self.assertNotIn('mix_on', self.device_poll())
        self.assertEqual(send(1,True),409)
        g=self.arm()
        self.assertEqual(send(2,True),202)
        self.assertEqual(self.device_poll()['mix_on'],1)
        report(42,3,True)
        self.post('/operator/stop',dict(grant=g))
        self.assertNotIn('mix_on',self.device_poll())
        self.assertTrue(self.read('/state').json['telemetry']['upper']['mixer_output'])
        self.assertEqual(send(3,False),202)
        report(43,3,True)
        self.assertNotIn('mix_on',self.device_poll())
        self.assertEqual(send(3,False),202)
        self.now+=1.51
        self.assertNotIn('mix_on',self.device_poll())

    def test_one_shot_jog_expires_even_if_lease_is_renewed(self):
        self.online()
        grant = self.arm()
        servo = dict(mode=4, value=-1)
        self.assertEqual(self.drive(grant, 1, job=dict(mode=3, value=1500)).status_code, 400)
        self.assertEqual(self.drive(grant, 1, job=dict(mode=1, value=41)).status_code, 400)
        self.assertEqual(self.drive(grant, 1, 150, 150, job=servo).status_code, 400)
        self.assertEqual(self.drive(grant, 1, job=servo).status_code, 202)
        self.assertEqual(self.device_poll()['jog_id'], 1)
        self.assertEqual(self.drive(grant, 2, job=dict(mode=2, value=5)).status_code, 422)
        self.now += 0.15
        self.assertEqual(self.drive(grant, 2).status_code, 204)
        self.report(jog=dict(id=1, grant=grant+1, phase='confirmed'))
        self.assertEqual(self.read('/state').json['jog']['phase'], 'pending')
        self.report(jog=dict(id=1, grant=grant, phase='confirmed'))
        self.assertNotIn('jog_id', self.device_poll())
        self.assertEqual(self.read('/state').json['jog']['phase'], 'confirmed')
        self.assertEqual(self.device_poll()['grant'], grant)

    def test_vehicle_confirmation_rejection_and_slide_hold_release(self):
        self.online()
        grant=self.arm()
        self.assertFalse(self.read('/state').json['vehicle_confirmed'])
        self.report(control_grant=grant, armed=True)
        self.assertTrue(self.read('/state').json['vehicle_confirmed'])
        self.assertEqual(self.drive(grant, 1, hold=dict(mode=5, value=3601)).status_code,400)
        self.assertEqual(self.drive(grant, 1, hold=dict(mode=5, value=3600)).status_code,204)
        self.assertEqual(self.device_poll()['hold_value'],3600)
        self.assertEqual(self.drive(grant, 2).status_code,204)
        self.assertNotIn('hold_mode',self.device_poll())
        self.report(rejected_grant=grant,armed=False)
        self.assertFalse(self.read('/state').json['lease_owned'])
        self.assertEqual(self.device_poll()['grant'],0)

    def test_servo_hold_and_paused_view_cancel_outstanding_job(self):
        self.online()
        grant=self.arm()
        self.assertEqual(self.drive(grant,1,hold=dict(mode=3,value=2)).status_code,400)
        self.assertEqual(self.drive(grant,1,hold=dict(mode=3,value=-1)).status_code,204)
        self.assertEqual(self.device_poll()['hold_value'],-1)
        self.assertEqual(self.drive(grant,2,cancel_job=True).status_code,204)
        self.assertNotIn('hold_mode',self.device_poll())
        self.assertEqual(self.drive(grant,3,job=dict(mode=4,value=1)).status_code,202)
        self.assertIn('jog_id',self.device_poll())
        self.assertEqual(self.drive(grant,4,100,100,cancel_job=True).status_code,400)
        self.assertEqual(self.drive(grant,4,cancel_job=True).status_code,204)
        self.assertNotIn('jog_id',self.device_poll())

    def test_frame_poll_only_delivers_new_jpeg(self):
        self.online()
        first=self.read('/frame/1')
        frame_id=first.headers['X-Robot-Frame-Id']
        self.assertEqual(first.headers['X-Robot-Frame-Age-Ms'],'0')
        self.assertEqual(self.read('/frame/1?after='+frame_id).status_code,204)
        self.now+=.5
        self.put_frame(1)
        self.now+=.25
        second=self.read('/frame/1?after='+frame_id)
        self.assertNotEqual(second.headers['X-Robot-Frame-Id'],frame_id)
        self.assertEqual(second.headers['X-Robot-Frame-Age-Ms'],'250')

    def test_jog_requires_compatible_device(self):
        self.online()
        grant = self.arm()
        response = self.device.post('/api/v1/device/telemetry', headers=self.device_headers,
                                    json=dict(local_enable=True, stm32_online=True, estop=False))
        self.assertEqual(response.status_code, 204)
        self.assertEqual(self.drive(grant, 1, job=dict(mode=1, value=5)).status_code, 422)
        self.assertNotIn('jog_id', self.device_poll())
        self.assertEqual(self.device_poll()['grant'], grant)

    def test_auth_logout_and_cross_origin(self):
        self.online()
        self.arm()
        other = self.browser.application.test_client()
        self.assertEqual(other.get('/api/v1/frame/1').status_code, 401)
        self.assertEqual(other.get('/api/v1/device/command').status_code, 401)
        self.assertEqual(self.browser.post('/api/v1/operator/stop', headers={'Origin': 'https://other.invalid'}).status_code, 403)
        self.assertEqual(self.post('/logout', {}).status_code, 204)
        self.assertEqual(self.device_poll()['grant'], 0)
        self.assertEqual(self.read('/state').status_code, 401)


if __name__ == '__main__':
    unittest.main()

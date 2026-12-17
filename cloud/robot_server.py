"""Single-vehicle dashboard and short-lived command relay, behind HTTPS."""

import os
import tempfile
import re
import json
from flask_sock import Sock
from werkzeug.exceptions import HTTPException
import hashlib
import secrets
import socket
import struct
import time
import zlib
from collections import deque
from itertools import count
from pathlib import Path
from threading import Lock

from flask import Flask, abort, jsonify, make_response, redirect, request, send_from_directory, session
from werkzeug.security import check_password_hash

LEASE_SECONDS = 0.25
IDLE_LEASE_SECONDS = 0.9
DEVICE_FRESH = 2.5
VIDEO_FRESH = 1.5
LEGACY_DRIVE_MAX_DUTY = 200
DRIVE_MAX_DUTY = 600
PREVIOUS_DRIVE_MAX_DUTY = 350
MAX_JPEG = 60 * 1024
MAX_OTA = 0x140000
OTA_MARKER = b'TREE_ROBOT_S3_RC_OTA_V1'
CLOUD_OTA_MARKER = b'TREE_V42_ESP32_CLOUD_OTA_V1'
STM32_OTA_MAGIC = b'TRSTM42\0'
STM32_HEADER = struct.Struct('<8s4I')
STM32_SLOT_IMAGE_MAX = 0x20000 - 32
BENCH_LEASE = 2.8
BENCH_OFFER = 1.1
BENCH_OPERATIONS = {
    1: {0}, 2: {0}, 3: {0}, 4: {0, 1}, 5: range(-256, 257),
    6: {0}, 7: {0}, 8: {-20, -5, 5, 20}, 9: {0}, 10: {0},
    13: {200, 400, 800, 1200, 1800, 2400, 3600}, 16: {0}, 17: {0},
    18: range(200, 7201), 19: range(200, 7201),
    20: {0}, 21: {50, 75, 100}, 22: {0},
}
ACTUATOR_PROTOCOL = 'zp10s-finite-v1'
ASSETS = {'styles.css', 'preview.js', 'operator.js', 'live.js', 'robot-v16.png', 'robot-side.png', 'films.js'}


def valid_stm32_package(image):
    if len(image) < STM32_HEADER.size:
        return False
    magic, size_a, crc_a, size_b, crc_b = STM32_HEADER.unpack_from(image)
    if magic != STM32_OTA_MAGIC or size_a + size_b + STM32_HEADER.size != len(image):
        return False
    offset = STM32_HEADER.size
    for base, size, crc in ((0x08020000, size_a, crc_a), (0x08040000, size_b, crc_b)):
        if not 1024 <= size <= STM32_SLOT_IMAGE_MAX or size % 4:
            return False
        stack, reset = struct.unpack_from('<2I', image, offset)
        if not (0x20000000 < stack <= 0x20020000 and stack % 8 == 0 and reset & 1
                and base <= reset < base + size and zlib.crc32(image[offset:offset + size]) == crc):
            return False
        offset += size
    return True


def create_app(settings=None):
    settings = os.environ if settings is None else settings
    app = Flask(__name__)
    app.config.update(
        SECRET_KEY=settings['ROBOT_SESSION_KEY'], MAX_CONTENT_LENGTH=MAX_JPEG,
        SESSION_COOKIE_NAME='__Host-robot', SESSION_COOKIE_SECURE=True,
        SESSION_COOKIE_HTTPONLY=True, SESSION_COOKIE_SAMESITE='Lax',
        PERMANENT_SESSION_LIFETIME=1800, SESSION_REFRESH_EACH_REQUEST=False,
    )
    expected_origin = settings['ROBOT_ORIGIN']
    socket_origin = expected_origin.replace('https://', 'wss://', 1)
    browser_origins = {expected_origin, *settings.get('ROBOT_OPERATOR_ORIGINS', '').split()}
    device_token = settings['ROBOT_DEVICE_TOKEN']
    if len(device_token) < 24 or len(app.secret_key) < 32:
        raise ValueError('Use randomly generated device and session credentials')
    operator = settings['ROBOT_OPERATOR']
    password_hash = settings['ROBOT_PASSWORD_HASH']
    web = Path(settings.get('ROBOT_WEB_DIR', Path(__file__).resolve().parents[1] / 'reports/云端联调设计'))
    bench_default = web.parent / 'spray_bench' if 'ROBOT_WEB_DIR' in settings else web.parents[1] / 'software/spray_bench'
    bench_web = Path(settings.get('ROBOT_BENCH_WEB_DIR', bench_default))
    app.config['SOCK_SERVER_OPTIONS'] = dict(max_message_size=1024)
    sock = Sock(app)
    ws_enabled = settings.get('ROBOT_WSS', '1') == '1'
    guard = Lock()
    operator_links = {}
    device_link = None
    last_lock = mixer_job = None
    frames, attempts, sessions = {}, {}, {}
    frame_ids = count(1)
    events = deque(maxlen=60)
    telemetry, telemetry_at, lease, last_poll, camera, camera_at = {}, float('-inf'), None, float('-inf'), 1, float('-inf')
    ota = None
    bench_lease = bench_job = None

    def bench_sample(now):
        sample = telemetry.get('spray')
        connected = now - telemetry_at <= DEVICE_FRESH and now - last_poll <= DEVICE_FRESH
        supported = telemetry.get('spray_cloud') is True and isinstance(sample, dict)
        if not connected or not supported:
            return dict(available=False, device_online=connected, supported=supported)
        return dict(sample, device_online=True, supported=True, encoders=telemetry.get('encoders', sample.get('encoders')))

    def expire_bench(now):
        nonlocal bench_lease, bench_job
        boot = telemetry.get('boot_id')
        if bench_lease and (now >= bench_lease['until'] or boot != bench_lease['boot_id'] or
                            sessions.get(bench_lease['sid'], 0) <= now):
            bench_lease = None
        if bench_job and (now >= bench_job['until'] or boot != bench_job['boot_id'] or
                          (bench_job['op'] != 0 and not bench_lease)):
            bench_job = None

    def bench_offer(now):
        expire_bench(now)
        offer = {}
        if bench_lease:
            offer = dict(boot_id=bench_lease['boot_id'], key=bench_lease['key'],
                         lease_ms=max(0, int((bench_lease['until']-now)*1000)))
        if bench_job:
            offer.update(boot_id=bench_job['boot_id'], id=bench_job['id'], op=bench_job['op'],
                         arg=bench_job['arg'], ttl_ms=max(0, int((bench_job['until']-now)*1000)))
        return dict(spray=offer) if offer else {}

    def record(text, kind='info'):
        events.appendleft([time.strftime('%H:%M:%S'), text, kind])

    def browser(require=True):
        sid = session.get('sid')
        with guard:
            current = sessions.get(sid, 0) > time.monotonic()
        if require and not current:
            abort(401)
        return sid if current else None

    def ota_operator():
        conn = request.environ.get('gunicorn.socket')
        if isinstance(conn, socket.socket) and conn.family == socket.AF_UNIX:
            try:
                _, uid, _ = struct.unpack('3i', conn.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12))
                if uid == 0:
                    return
            except (AttributeError, OSError):
                pass
        browser()

    def device():
        supplied = request.headers.get('Authorization', '')
        if not secrets.compare_digest(supplied.encode(), f'Bearer {device_token}'.encode()):
            abort(401)

    def revoke(reason, now):
        nonlocal lease, last_lock
        if not lease:
            return
        last_lock = dict(reason=reason, seq=lease['seq'], boot_id=lease['boot_id'],
                         transport='wss' if device_link else 'https',
                         frame_age_ms=int(1000*(now-frames[camera][0])) if camera in frames else None,
                         telemetry_age_ms=int(1000*(now-telemetry_at)),
                         input_gap_ms=int(1000 * (now - lease['received'])),
                         device_gap_ms=int(1000 * (now - last_poll)) if last_poll != float('-inf') else None)
        app.logger.warning('control_lock %s', json.dumps(last_lock, separators=(',', ':')))
        record(f"操控已锁定 · {reason} · 序号 {lease['seq']}", 'warn')
        lease = None

    def expire(now):
        if not lease:
            return
        reason = control_blocker(now)
        if telemetry.get('boot_id') != lease['boot_id']:
            reason = 'device_reboot'
        elif telemetry.get('rejected_grant') == lease['grant']:
            reason = 'vehicle_rejected'
        elif sessions.get(lease['sid'], 0) <= now:
            reason = 'session_expired'
        elif not reason and now >= lease['until']:
            reason = 'input_timeout'
        if reason:
            revoke(reason, now)

    def job_status(now):
        if not lease or not lease['jog_id']:
            return None
        result = telemetry.get('jog')
        phase = 'timeout' if now > lease['job_until'] + 0.7 else 'pending'
        if (isinstance(result, dict) and result.get('id')==lease['jog_id'] and
                result.get('grant')==lease['grant'] and result.get('phase') in ('confirmed','rejected')):
            phase=result['phase']
        return dict(id=lease['jog_id'], phase=phase)

    def control_ready(now):
        return control_blocker(now) is None

    def control_blocker(now):
        expire_bench(now)
        if bench_lease or bench_job or (now - telemetry_at <= DEVICE_FRESH and telemetry.get('spray_remote') is True):
            return 'lan_control'
        if ota and now < ota['until']:
            return 'ota_active'
        if now - last_poll > DEVICE_FRESH:
            return 'command_offline'
        if now - telemetry_at > DEVICE_FRESH:
            return 'telemetry_offline'
        if telemetry.get('estop') is True:
            return 'estop'
        if telemetry.get('stm32_online') is not True or telemetry.get('estop') is not False:
            return 'stm32_offline'
        if telemetry.get('lan_control') is True:
            return 'lan_control'
        # Older vehicle versions expose only the raw bench owner and state.
        spray = telemetry.get('spray')
        if telemetry.get('spray_owns_control') is True or (isinstance(spray, dict) and
                (spray.get('owner') is True or spray.get('state', 0) in range(1, 14))):
            return 'spray_active'
        if telemetry.get('local_enable') is not True:
            return 'local_authorization'
        return None

    def control_details(now):
        return dict(
            control_blocker=control_blocker(now), last_lock=last_lock,
            device_transport='wss' if device_link else 'https', ws_available=ws_enabled,
            input_gap_ms=lease['gap'] if lease else None,
            command_age_ms=int((now - last_poll) * 1000) if last_poll != float('-inf') else None,
            telemetry_age_ms=int((now - telemetry_at) * 1000) if telemetry_at != float('-inf') else None,
            local_enable=telemetry.get('local_enable'), stm32_online=telemetry.get('stm32_online'),
            boot_id=telemetry.get('boot_id'), lan_control=telemetry.get('lan_control') is True,
            camera=camera,
            frame_age_ms=int((now - frames[camera][0]) * 1000) if camera in frames else None,
        )

    def drive_max_duty(now):
        if now - telemetry_at <= DEVICE_FRESH:
            cap = telemetry.get('drive_max_duty')
            if type(cap) is int and cap in (PREVIOUS_DRIVE_MAX_DUTY, DRIVE_MAX_DUTY):
                return cap
        return LEGACY_DRIVE_MAX_DUTY

    def ota_state(now):
        expire_bench(now)
        enabled = (now - telemetry_at <= DEVICE_FRESH and telemetry.get('cloud_ota') is True
                   and telemetry.get('stm32_online') is True and telemetry.get('local_enable') is True
                   and telemetry.get('armed') is False and telemetry.get('estop') is False
                   and telemetry.get('lan_control') is not True
                   and now - last_poll <= DEVICE_FRESH and not lease and not bench_lease and not bench_job
                   and telemetry.get('spray_remote') is not True)
        phase = 'idle' if ota is None else 'expired' if now >= ota['until'] and ota['phase'] in ('queued', 'writing', 'rebooting') else ota['phase']
        can_upload = enabled and not (ota and now < ota['until'])
        stm32 = telemetry.get('stm32_ota') is True and now - telemetry_at <= DEVICE_FRESH
        return dict(phase=phase, can_upload=can_upload, stm32_can_upload=can_upload and stm32,
                    target=ota['target'] if ota else None, stm32_slot=telemetry.get('stm32_slot') if stm32 else None,
                    stm32_generation=telemetry.get('stm32_generation') if stm32 else None,
                    error=ota.get('error') if ota else None, firmware=telemetry.get('firmware'))

    def obj():
        value = request.get_json(silent=True)
        if not isinstance(value, dict):
            abort(400)
        return value

    @app.before_request
    def check_origin():
        if request.path.startswith('/api/v1/ws/'):
            if not ws_enabled:
                abort(404)
            if request.path == '/api/v1/ws/device':
                device()
            else:
                if request.headers.get('Origin') not in browser_origins:
                    abort(403)
                browser()
        if request.method == 'POST' and not request.path.startswith('/api/v1/device/'):
            if request.headers.get('Origin') not in browser_origins:
                abort(403)

    @app.after_request
    def response_headers(response):
        response.headers['X-Content-Type-Options'] = 'nosniff'
        response.headers['X-Frame-Options'] = 'DENY'
        response.headers['Cache-Control'] = 'no-store'
        response.headers['Content-Security-Policy'] = f"default-src 'self'; connect-src 'self' {socket_origin}; img-src 'self' blob:; script-src 'self'; style-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'self'"
        return response

    @app.errorhandler(400)
    @app.errorhandler(401)
    @app.errorhandler(403)
    @app.errorhandler(409)
    @app.errorhandler(413)
    @app.errorhandler(422)
    @app.errorhandler(429)
    @app.errorhandler(503)
    @app.errorhandler(504)
    def api_error(error):
        return jsonify(error=error.description), error.code

    # The cloud console and bench use the same read-only wheel renderer.
    @app.get('/wheel_status.js')
    def wheel_status_asset():
        return send_from_directory(bench_web, 'wheel_status.js')

    @app.get('/')
    def page():
        html = (web / 'index.html').read_text(encoding='utf-8')
        return html.replace('<html lang="zh-CN">', '<html lang="zh-CN" data-live="true">', 1)

    @app.get('/<asset>')
    def asset(asset):
        if asset not in ASSETS:
            abort(404)
        return send_from_directory(web, asset)

    # The single operator archives recordings after parking. Never use
    # the controller lock or the public asset directory for the archive.
    film_dir = Path(settings.get('ROBOT_FILM_DIR',
                                 Path(os.environ.get('STATE_DIRECTORY', app.instance_path)) / 'films'))
    film_lock = Lock()
    max_video = 48 * 1024**2
    max_log = 4 * 1024**2
    quota = int(settings.get('ROBOT_FILM_QUOTA', 2 * 1024**3))

    @app.get('/films/')
    def films_page():
        return send_from_directory(web, 'films.html')

    @app.get('/api/v1/films')
    def film_list():
        browser()
        with film_lock:
            entries = sorted(film_dir.glob('*/info.json'), reverse=True)
            return jsonify([json.loads(p.read_text('utf8')) for p in entries])

    @app.get('/api/v1/films/<key>/<name>')
    def film_download(key, name):
        browser()
        if not re.fullmatch('[0-9]{13}', key) or name not in ('mp4', 'webm', 'jsonl'):
            abort(404)
        return send_from_directory(film_dir / key, key + '.' + name, as_attachment=True)

    @app.post('/api/v1/films')
    def save_film():
        browser()
        request.max_content_length = max_video + max_log + 65536
        request.max_form_parts = 2
        video, log = request.files.get('video'), request.files.get('log')
        if not video or not log:
            abort(400)
        key, _, ext = video.filename.partition('.')
        if (not re.fullmatch('[0-9]{13}', key) or ext not in ('mp4', 'webm')
                or log.filename != key + '.jsonl'):
            abort(400)
        size = video.stream.seek(0, 2)
        video.stream.seek(0)
        magic = video.read(12)
        video.stream.seek(0)
        if size > max_video:
            abort(413)
        if size < 16 or not (magic[4:8] == b'ftyp' if ext == 'mp4' else magic[:4] == bytes.fromhex('1a45dfa3')):
            abort(422)
        data = log.read(max_log + 1)
        if len(data) > max_log:
            abort(413)
        counts, states, last, ended = [0, 0], 0, -1, False
        try:
            for i, raw in enumerate(data.splitlines()):
                if len(raw) > 32768 or ended:
                    abort(422)
                row = json.loads(raw.decode('utf8'))
                ms, kind = row['ms'], row['kind']
                if type(ms) is not int or not 0 <= ms <= 3600000 or ms < last:
                    abort(422)
                last = ms
                if i == 0:
                    if kind != 'start' or row['id'] != int(key):
                        abort(422)
                elif kind == 'frame':
                    slot = row['slot']
                    if type(slot) is not int or slot not in (0, 1):
                        abort(422)
                    counts[slot] += 1
                elif kind == 'state' and isinstance(row['state'], dict):
                    states += 1
                elif kind == 'end' and row['frames'] == counts:
                    ended = True
                else:
                    abort(422)
        except (KeyError, ValueError, TypeError, RecursionError):
            abort(422)
        if not ended or not states or not sum(counts):
            abort(422)
        info = dict(id=key, ext=ext, frames=counts, duration_ms=last, samples=states, size=size+len(data))
        with film_lock:
            film_dir.mkdir(parents=True, exist_ok=True, mode=0o700)
            if (film_dir / key).exists():
                abort(409)
            if sum(p.stat().st_size for p in film_dir.glob('*/*')) + info['size'] > quota:
                abort(413)
            with tempfile.TemporaryDirectory(dir=film_dir) as staging:
                path = Path(staging)
                video.save(path / video.filename)
                (path / log.filename).write_bytes(data)
                (path / 'info.json').write_text(json.dumps(info), encoding='utf8')
                path.rename(film_dir / key)
        return jsonify(info), 201

    @app.get('/spray-bench/')
    def bench_page():
        if not browser(False):
            return redirect('/')
        html = (bench_web / 'index.html').read_text(encoding='utf-8')
        return html.replace('<html lang="zh-CN">', '<html lang="zh-CN" data-cloud="true">', 1)

    @app.get('/spray-bench/<asset>')
    def bench_asset(asset):
        browser()
        if asset not in ('field.html', 'field.js', 'field.css', 'bench.js', 'bench.css', 'wheel_status.js', 'limits.html', 'limits.js'):
            abort(404)
        if asset in ('limits.html', 'field.html'):
            html = (bench_web / asset).read_text(encoding='utf-8')
            return html.replace('<html lang="zh-CN">', '<html lang="zh-CN" data-cloud="true">', 1)
        return send_from_directory(bench_web, asset)

    @app.get('/api/v1/spray')
    def bench_status():
        browser()
        with guard:
            return jsonify(bench_sample(time.monotonic()))

    @app.post('/api/v1/spray')
    @app.post('/api/v1/spray/stop')
    def bench_command():
        nonlocal bench_lease, bench_job
        sid = browser()
        data = obj()
        stop_bench = request.path.endswith('/stop')
        op, arg = (0, 0) if stop_bench else (data.get('op'), data.get('arg'))
        if (type(op) is not int or type(arg) is not int or
                (not stop_bench and (arg not in BENCH_OPERATIONS.get(op, ()) or (op == 5 and arg == 0)))):
            abort(400, '台架指令参数无效')
        now = time.monotonic()
        with guard:
            expire(now)
            expire_bench(now)
            boot = telemetry.get('boot_id')
            sample = bench_sample(now)
            if (type(boot) is not int or not 1 <= boot < 2**31 or
                    now - last_poll > DEVICE_FRESH or telemetry.get('spray_cloud') is not True or
                    now - telemetry_at > DEVICE_FRESH):
                abort(503, '车端离线或需要云端台架固件')
            if stop_bench:
                if not bench_lease and telemetry.get('spray_remote') is not True:
                    abort(409, '当前没有云端台架操作')
                bench_lease = None
            elif op == 1:
                if (lease or bench_lease or bench_job or telemetry.get('lan_control') is True or
                        telemetry.get('armed') is not False or telemetry.get('local_enable') is not True or
                        telemetry.get('stm32_online') is not True or telemetry.get('estop') is not False or
                        ota and now < ota['until'] or sample.get('available') is not True or
                        not isinstance(sample.get('config'), int) or not sample['config'] & 1 or
                        sample.get('state') not in (0, 1, 8, 9)):
                    abort(409, '请先停止遥控或升级，确认台架停稳并在线')
                bench_lease = dict(sid=sid, key=secrets.randbelow(2**31-1)+1,
                                   boot_id=boot, until=now+BENCH_LEASE, seq=0)
            else:
                seq = data.get('seq')
                if (not bench_lease or bench_lease['sid'] != sid or data.get('token') != bench_lease['key'] or
                        type(seq) is not int or not bench_lease['seq'] < seq < 2**31):
                    return jsonify(error='台架会话已结束', session_expired=True), 409
                if op != 2 and bench_job:
                    abort(409, '正在等待车端确认前一条指令')
                bench_lease.update(seq=seq, until=now+BENCH_LEASE)
                if op == 2:
                    return jsonify(sample)
            key = bench_lease['key'] if bench_lease else None
            job = dict(id=secrets.randbelow(2**31-1)+1, boot_id=boot, op=op, arg=arg, until=now+BENCH_OFFER)
            bench_job = job

        # Wait for the ESP32 receipt without occupying the state lock. The page
        # subsequently checks the STM32 command sequence before showing completion.
        deadline = now + 2.15
        while time.monotonic() < deadline:
            with guard:
                receipt = telemetry.get('spray_receipt')
                if (telemetry.get('boot_id') == boot and isinstance(receipt, dict) and receipt.get('id') == job['id']):
                    if bench_job is job:
                        bench_job = None
                    if op == 3 or (op == 1 and receipt.get('code') != 202):
                        if bench_lease and bench_lease['key'] == key:
                            bench_lease = None
                    if receipt.get('code') != 202:
                        abort(409, '车端拒绝指令，请核对台架状态')
                    return (jsonify(token=key, seq=receipt.get('seq')), 202)
                if bench_job is not None and bench_job is not job:
                    abort(409, '台架指令已被停止指令替换')
            time.sleep(0.035)
        with guard:
            if bench_job is job:
                bench_job = None
            if op == 1 and bench_lease and bench_lease['key'] == key:
                bench_lease = None
        abort(504, '未确认车端收到指令，请检查现场状态')

    @app.post('/api/v1/login')
    def login():
        now = time.monotonic()
        address = request.headers.get('X-Real-IP', request.remote_addr)
        with guard:
            if len(attempts) >= 1024:
                for key, entries in list(attempts.items()):
                    if now - entries[-1] > 60:
                        del attempts[key]
                if address not in attempts and len(attempts) >= 1024:
                    abort(429, '尝试过于频繁，请稍后再试')
            previous = attempts.setdefault(address, deque())
            while previous and now - previous[0] > 60:
                previous.popleft()
            if len(previous) >= 6:
                abort(429, '尝试过于频繁，请稍后再试')
            previous.append(now)
        body = obj()
        name, password = body.get('username'), body.get('password')
        if not isinstance(name, str) or not isinstance(password, str) or len(password) > 128:
            abort(400)
        valid_password = check_password_hash(password_hash, password)
        if name != operator or not valid_password:
            abort(401, '账号或密码不正确')
        old_sid = browser(False)
        session.clear()
        session.permanent = True
        sid = secrets.token_urlsafe(24)
        session['sid'] = sid
        with guard:
            sessions.pop(old_sid, None)
            for key, deadline in list(sessions.items()):
                if deadline <= now:
                    sessions.pop(key)
            sessions[sid] = now + 1800
        return jsonify(operator=operator)

    @app.post('/api/v1/logout')
    def logout():
        nonlocal lease
        sid = browser(False)
        with guard:
            sessions.pop(sid, None)
            if lease and lease['sid'] == sid:
                revoke('logout', time.monotonic())
        session.clear()
        return '', 204

    @app.get('/api/v1/state')
    def state():
        sid = browser()
        now = time.monotonic()
        with guard:
            expire(now)
            return jsonify(
                operator=operator,
                telemetry=telemetry if now - telemetry_at <= DEVICE_FRESH else {},
                device_online=now - telemetry_at <= DEVICE_FRESH,
                control_ready=control_ready(now), lease_owned=bool(lease and lease['sid'] == sid),
                lease_busy=bool(lease and lease['sid'] != sid), **control_details(now),
                vehicle_confirmed=bool(lease and lease['sid'] == sid and telemetry.get('control_grant') == lease['grant']
                                       and telemetry.get('armed') is True),
                drive_max_duty=drive_max_duty(now),
                jog=job_status(now) if lease and lease['sid'] == sid else None,
                ota=ota_state(now),
                events=list(events),
            )

    @app.post('/api/v1/camera')
    def select_camera():
        nonlocal camera, camera_at
        sid = browser()
        selection = obj()
        value = selection.get('port')
        if type(value) is not int or value not in (1, 2):
            abort(400)
        now = time.monotonic()
        with guard:
            expire(now)
            if lease and lease['sid'] != sid:
                abort(409, '其他操作员正在操控')
            if selection.get('check') is True:
                expire_bench(now)
                if (lease or bench_lease or bench_job or now - telemetry_at > DEVICE_FRESH
                        or now - last_poll > DEVICE_FRESH or telemetry.get('armed') is not False
                        or telemetry.get('stm32_online') is not True or telemetry.get('estop') is not False
                        or telemetry.get('lan_control') or telemetry.get('spray_owns_control')
                        or (ota and now < ota['until'])):
                    abort(409, '设备离线、占用或未锁定，请先结束操控与台架任务')
            if camera != value:
                camera = value
                frames.pop(value, None)
                record(f'切换到相机端口 {value}')
            camera_at = now
        return '', 204

    @app.get('/api/v1/frame/<int:port>')
    def frame(port):
        browser()
        with guard:
            now = time.monotonic()
            item = frames.get(port)
            if port != camera or not item or now - item[0] > VIDEO_FRESH:
                return '', 204
            frame_id = str(item[2])
            if request.args.get('after') == frame_id:
                return '', 204
            response = make_response(item[1])
            response.headers['X-Robot-Frame-Id'] = frame_id
            response.headers['X-Robot-Frame-Age-Ms'] = str(int((now - item[0]) * 1000))
        response.mimetype = 'image/jpeg'
        return response

    @app.post('/api/v1/operator/arm')
    def arm():
        nonlocal lease
        sid = browser()
        wire = (obj() if request.data else {}).get('link')
        if wire is not None and not isinstance(wire, str):
            abort(400)
        now = time.monotonic()
        with guard:
            expire(now)
            if wire is not None and operator_links.get(wire) != sid:
                abort(409, '控制连接已更换，请重新启用')
            if lease or not control_ready(now):
                abort(409, '请确认车辆在线、车端已授权，且没有其他操控会话')
            grant = secrets.randbelow(2**31 - 2) + 1
            lease = dict(sid=sid, grant=grant, boot_id=telemetry.get('boot_id'), seq=0, until=now + IDLE_LEASE_SECONDS,
                         command={}, jog_id=0, job={}, job_until=0, received=now, gap=0, wire=wire)
            record('操控租约已签发')
        return jsonify(grant=grant, stamp=int(now * 1000))

    @app.post('/api/v1/operator/command')
    def command():
        return accept_command(browser(), obj(), None)

    def accept_command(sid, data, wire):
        def integer(name, lower, upper):
            value = data.get(name)
            if type(value) is not int or not lower <= value <= upper:
                abort(400)
            return value
        seq = integer('seq', 1, 2**31 - 1)
        drive = dict(left=integer('left', -DRIVE_MAX_DUTY, DRIVE_MAX_DUTY),
                     right=integer('right', -DRIVE_MAX_DUTY, DRIVE_MAX_DUTY),
                     mixer=integer('mixer', 0, 1), pump=integer('pump', 0, 1))
        job = data.get('job')
        hold = data.get('hold')
        cancel_job = data.get('cancel_job', False)
        if type(cancel_job) is not bool or (cancel_job and (hold is not None or job is not None or any(drive.values()))):
            abort(400, '暂停时只能发送停止指令')
        if hold is not None and (not isinstance(hold, dict) or job is not None or any(drive.values()) or
                type(hold.get('mode')) is not int or type(hold.get('value')) is not int or not (
                    (hold['mode']==3 and hold['value'] in (-1,1)) or
                    (hold['mode'] in (5,6) and 16 <= hold['value'] <= 3600))):
            abort(400, '舵机或滑台长按参数超出范围')
        if job is not None:
            if not isinstance(job, dict) or any(drive.values()):
                abort(400)
            mode, value = job.get('mode'), job.get('value')
            if type(mode) is not int or type(value) is not int or not (
                (mode in (1, 2) and 1 <= value <= 40) or
                (mode == 4 and value in (-1, 1))
            ):
                abort(400)
        with guard:
            now = time.monotonic()
            expire(now)
            if (not lease or lease['sid'] != sid or lease['wire'] != wire
                    or lease['grant'] != data.get('grant') or seq <= lease['seq']):
                abort(409, '操控已锁定，请重新启用')
            if wire and (job or hold or any(drive.values())):
                # The sender echoes the last server timestamp, independent of browser clock.
                stamp = data.get('stamp')
                if type(stamp) is not int or not 0 <= int(now * 1000) - stamp < 250:
                    revoke('input_stale', now)
                    abort(409, '控制数据已过期，已停车锁定')
                if telemetry.get('armed') is not True or telemetry.get('control_grant') != lease['grant']:
                    abort(409, '尚未收到本次启用的车端确认')
            if max(abs(drive['left']), abs(drive['right']))>drive_max_duty(now):
                abort(400, '超过车辆当前的 PWM 上限')
            if hold is not None:
                capability = telemetry.get('actuator_test')
                required = 'servo_hold' if hold['mode']==3 else 'slide_hold'
                if not isinstance(capability, dict) or capability.get(required) is not True:
                    abort(422, '执行机构长按需要配套的固件')
                if job_status(now) and job_status(now)['phase']=='pending':
                    abort(422, '请等待上一次点动确认')
                drive.update(hold_mode=hold['mode'], hold_value=hold['value'])
            if job is not None:
                test = telemetry.get('actuator_test')
                capability = 'servo' if mode == 4 else 'slide'
                if (not isinstance(test, dict) or test.get('protocol') != ACTUATOR_PROTOCOL or
                        test.get(capability) is not True or test.get('pending') or test.get('mode') != 0):
                    abort(422, '执行机构未就绪，请确认两块主控均已更新，并等待上一次点动结束')
                if job_status(now) and job_status(now)['phase']=='pending':
                    abort(422, '请等待上一次点动结束')
            if cancel_job:
                lease.update(job={}, jog_id=0, job_until=0)
            will_send_job = job is not None or (now < lease['job_until'] and job_status(now)['phase']=='pending')
            interval = LEASE_SECONDS if any(drive.values()) or will_send_job else IDLE_LEASE_SECONDS
            lease.update(command=drive, until=now + interval, seq=seq,
                         gap=int((now - lease['received']) * 1000), received=now)
            if job is not None:
                lease.update(job=dict(mode=mode, value=value), jog_id=seq, job_until=now + 0.80)
            elif any(drive.values()):
                lease.update(job={}, jog_id=0, job_until=0)
        return (jsonify(jog_id=seq),202) if job is not None else ('',204)

    @app.post('/api/v1/operator/stop')
    def stop():
        sid = browser()
        data = obj() if request.data else {}
        reason = data.get('reason')
        if reason not in ('manual_stop','window_blur','page_hidden','page_exit','view_change',
                          'operator_timeout','browser_status_timeout','arm_timeout','confirmation_lost',
                          'operator_disconnected','operator_error'):
            reason = 'manual_stop'
        with guard:
            now = time.monotonic()
            expire(now)
            if lease and lease['sid'] == sid and data.get('grant', lease['grant']) == lease['grant']:
                revoke(reason, now)
        return '', 204

    @app.post('/api/v1/operator/mixer')
    def set_mixer():
        nonlocal mixer_job
        sid = browser()
        data = obj()
        level, rev = data.get('on'), data.get('rev')
        if type(level) is not bool or type(rev) is not int or not 1 <= rev <= 32767:
            abort(400)
        with guard:
            now = time.monotonic()
            expire(now)
            upper = telemetry.get('upper')
            if (not control_ready(now) or (lease and lease['sid'] != sid) or
                    not telemetry.get('boot_id') or not isinstance(upper, dict) or
                    upper.get('mixer_independent') is not True or upper.get('mixer_rev') != rev or
                    type(upper.get('mixer_output')) is not bool):
                abort(409, '车端忙或搅拌状态已变化，请刷新状态后重试')
            mixer_job = dict(on=level, rev=rev, boot=telemetry['boot_id'], until=now+1.5, sid=sid)
            record('请求独立搅拌' + ('开启' if level else '关闭'))
        return '', 202

    def mixer_offer(now):
        # Single-use compare-and-set. Never replay on reconnect, owner change or reboot.
        nonlocal mixer_job
        job = mixer_job
        if not job:
            return {}
        upper = telemetry.get('upper')
        if (now >= job['until'] or not control_ready(now) or sessions.get(job['sid'],0) <= now
                or (lease and lease['sid'] != job['sid']) or telemetry.get('boot_id') != job['boot']
                or not isinstance(upper,dict) or upper.get('mixer_rev') != job['rev']
                or type(upper.get('mixer_output')) is not bool):
            mixer_job = None
            return {}
        return dict(mix_boot=job['boot'], mix_rev=job['rev'], mix_on=int(job['on']),
                    mix_ms=int(1000*(job['until']-now)))

    @app.post('/api/v1/device/telemetry')
    def report():
        nonlocal telemetry, telemetry_at, mixer_job
        device()
        sample = obj()
        now = time.monotonic()
        if type(sample.get('stm32_online')) is not bool or type(sample.get('local_enable')) is not bool:
            abort(400)
        if 'boot_id' in sample and (type(sample['boot_id']) is not int or not 1 <= sample['boot_id'] <= 2**31-1):
            abort(400)
        with guard:
            if now - telemetry_at > DEVICE_FRESH:
                record('设备上线')
            if (sample.get('boot_id') != telemetry.get('boot_id') and
                    sample.get('reset_reason') == 5):
                diag = sample.get('control_diag')
                stages = ('待机', '发送停止', '发送启用', '等待 STM32 确认', '确认完成', '操控转发')
                stage = diag.get('previous_stage') if isinstance(diag, dict) and diag.get('previous_valid') is True else None
                context = '，上次阶段为' + stages[stage] if type(stage) is int and 0 <= stage < len(stages) else ''
                record('ESP32 中断看门狗复位' + context + '，操控保持锁定', 'warn')
            if (sample.get('boot_id') != telemetry.get('boot_id') or now - telemetry_at > DEVICE_FRESH
                    or sample.get('lan_control') is True):
                frames.clear()
            if now - telemetry_at > DEVICE_FRESH:
                mixer_job = None
            telemetry, telemetry_at = sample, now
            if mixer_job:
                mixer_offer(now)
            expire(now)
        return '', 204

    @app.get('/api/v1/device/command')
    def poll():
        device()
        return jsonify(device_payload(None))

    def device_payload(link):
        nonlocal last_poll
        with guard:
            now = time.monotonic()
            if device_link != link:
                abort(409)
            expire(now)
            mix = mixer_offer(now)
            last_poll = now
            offer = dict(bench_offer(now), **mix)
            local = telemetry.get('lan_control') is True and now - telemetry_at <= DEVICE_FRESH
            selected = camera if not local and now - camera_at < 5 else 0
            if not lease:
                job = ota and now < ota['until'] and ota['phase']=='queued'
                if job:
                    return dict(grant=0, camera=0, ota=dict(id=ota['id'], size=len(ota['image']), sha256=ota['sha256'], target=ota['target']))
                if (ws_enabled and link is None and request.args.get('ws') == '1'
                        and not selected and not offer and not (ota and now < ota['until']) and not local):
                    offer = dict(offer, ws=True)
                return dict(grant=0, camera=0 if ota and now < ota['until'] else selected, **offer)
            remaining = max(0, int((lease['until'] - now) * 1000))
            job = dict(jog_id=lease['jog_id'], **lease['job']) if (
                now < lease['job_until'] and job_status(now)['phase']=='pending') else {}
            if job or any(lease['command'].values()):
                remaining=min(remaining,250)
            return dict(grant=lease['grant'], boot_id=lease['boot_id'], ttl_ms=remaining, camera=selected, seq=lease['seq'],
                           **lease['command'], **job, **mix)

    @sock.route('/api/v1/ws/device')
    def vehicle_socket(ws):
        nonlocal device_link, last_poll
        link = object()
        with guard:
            expire(time.monotonic())
            if (device_link or lease or bench_job or bench_lease or
                    (ota and time.monotonic() < ota['until']) or
                    (telemetry.get('lan_control') and time.monotonic() - telemetry_at <= DEVICE_FRESH)):
                return
            device_link = link
        try:
            while True:
                raw = ws.receive(timeout=2.5)
                if raw is None:
                    break
                # Strictly solicited samples. No stored, queued or replayed commands.
                if isinstance(raw, bytes):
                    raw = raw.decode('ascii')
                if not raw.isascii() or not raw.isdecimal() or len(raw) > 10:
                    break
                ws.send(json.dumps(dict(echo=int(raw), **device_payload(link)), separators=(',', ':')))
        except (ValueError, OSError, HTTPException):
            pass
        finally:
            with guard:
                if device_link is link:
                    revoke('device_disconnected', time.monotonic())
                    device_link = None
                    last_poll = float('-inf')

    @sock.route('/api/v1/ws/operator')
    def operator_socket(ws):
        sid = browser(False)
        link = secrets.token_urlsafe(18)
        with guard:
            if not sid or len(operator_links) >= 3:
                return
            operator_links[link] = sid
        try:
            ws.send(json.dumps(dict(link=link)))
            while True:
                raw = ws.receive(timeout=5)
                if not isinstance(raw, str) or not browser(False):
                    break
                if raw == 'ping':
                    ws.send('pong')
                    continue
                data = json.loads(raw)
                if not isinstance(data, dict):
                    break
                try:
                    _, code = accept_command(sid, data, link)
                    ack = dict(code=code)
                except HTTPException as exc:
                    with guard:
                        reason = (last_lock or {}).get('reason') if not lease else None
                    ack = dict(code=exc.code, error=exc.description, reason=reason)
                ack.update(grant=data.get('grant'), seq=data.get('seq'), stamp=int(time.monotonic()*1000))
                ws.send(json.dumps(ack))
                if ack['code'] not in (202, 204, 422):
                    break
        except (ValueError, RecursionError, OSError):
            pass
        finally:
            with guard:
                operator_links.pop(link, None)
                if lease and lease['wire'] == link:
                    revoke('operator_disconnected', time.monotonic())

    @app.get('/api/v1/device/diagnostics')
    def diagnostics():
        device()
        with guard:
            now = time.monotonic()
            return jsonify(**control_details(now), ota=ota_state(now), drive_max_duty=drive_max_duty(now),
                           firmware=telemetry.get('firmware'), reset_reason=telemetry.get('reset_reason'),
                           upper=telemetry.get('upper'), armed=telemetry.get('armed'),
                           control_diag=telemetry.get('control_diag'))

    @app.get('/api/v1/operator/ota')
    def get_ota():
        ota_operator()
        with guard:
            expire(time.monotonic())
            return jsonify(ota_state(time.monotonic()))

    @app.post('/api/v1/operator/ota')
    def upload_ota():
        nonlocal ota
        ota_operator()
        if request.mimetype != 'application/octet-stream':
            abort(400, '请选择 ESP32 应用 BIN 或 STM32 OTA 包')
        request.max_content_length = MAX_OTA
        image = request.get_data(cache=False)
        if image.startswith(STM32_OTA_MAGIC):
            if not valid_stm32_package(image):
                abort(400, 'STM32 固件包的地址、大小或 CRC 校验失败')
            target = 'stm32'
        elif (4096 <= len(image) <= MAX_OTA and image[0]==0xe9 and 1 <= image[1] <= 16
              and image[12:14]==b'\x09\x00' and image[32:36]==b'\x32\x54\xcd\xab'
              and OTA_MARKER in image and CLOUD_OTA_MARKER in image):
            target = 'esp32'
        else:
            abort(400, '请选择 V4.2 ESP32 应用 BIN 或 STM32 OTA 包')
        now = time.monotonic()
        with guard:
            expire(now)
            state = ota_state(now)
            if not state['can_upload']:
                abort(409, '请先停止操控，确认车辆在线且已开放云端升级')
            if target == 'stm32' and not state['stm32_can_upload']:
                abort(409, 'STM32 的 OTA 引导程序没有就绪')
            ota = dict(id=secrets.token_hex(16), image=image, sha256=hashlib.sha256(image).hexdigest(),
                       phase='queued', target=target, until=now+180)
            record(f'{target.upper()} 云端 OTA 已提交')
        return '', 202

    @app.get('/api/v1/device/ota/<job_id>')
    def download_ota(job_id):
        device()
        with guard:
            if not ota or job_id!=ota['id'] or time.monotonic()>=ota['until'] or ota['phase'] not in ('queued','writing'):
                abort(404)
            ota['phase']='writing'
            return make_response(ota['image'], 200, {'Content-Type':'application/octet-stream'})

    @app.post('/api/v1/device/ota/<job_id>')
    def report_ota(job_id):
        device()
        data=obj()
        phase=data.get('phase')
        error=data.get('error')
        with guard:
            if not ota or job_id!=ota['id']:
                abort(404)
            allowed={'queued':('failed',), 'writing':('rebooting','failed'),
                     'rebooting':('confirmed','failed')}
            if phase not in allowed.get(ota['phase'],()):
                if phase==ota['phase']:
                    return '', 204
                abort(409, '升级状态已变化')
            ota['phase']=phase
            if phase=='rebooting':
                ota['until']=time.monotonic()+120
            if phase in ('confirmed','failed'):
                ota['until']=time.monotonic()
                ota['image']=b''
                ota['error']=error[:100] if phase=='failed' and isinstance(error,str) else None
                record('ESP32 OTA 已确认' if phase=='confirmed' else 'ESP32 OTA 失败',
                       'info' if phase=='confirmed' else 'warn')
        return '', 204

    @app.post('/api/v1/device/frame/<int:port>')
    def put_frame(port):
        device()
        received = time.monotonic()
        raw_age = request.headers.get('X-Source-Age-Ms', '0')
        if not raw_age.isascii() or not raw_age.isdecimal() or len(raw_age) > 6:
            abort(400)
        captured = received - int(raw_age) / 1000
        jpeg = request.get_data(cache=False)
        if port not in (1, 2) or not (4 <= len(jpeg) <= MAX_JPEG and jpeg.startswith(b'\xff\xd8') and jpeg.endswith(b'\xff\xd9')):
            abort(400)
        with guard:
            previous = frames.get(port)
            if (camera == port and not telemetry.get('lan_control') and time.monotonic() - captured < VIDEO_FRESH
                    and (not previous or captured > previous[0])):
                frames[port] = (captured, jpeg, next(frame_ids))
        return '', 204

    return app

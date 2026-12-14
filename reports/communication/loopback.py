"""Exercise the real Flask endpoints on loopback. Never connects to a car."""
from pathlib import Path
import argparse
import json
import math
import sys
import threading
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[2]))
from cloud.test_control_socket import SocketTest


def run(seconds):
    case = SocketTest()
    done = threading.Event()
    failures = []
    times = []
    commands = []
    image = b'\xff\xd8'+bytes(14000)+b'\xff\xd9'
    workers = []

    def start(fn):
        def guarded():
            try:
                fn()
            except Exception as exc:
                failures.append(exc)
                done.set()
        worker = threading.Thread(target=guarded)
        workers.append(worker)
        worker.start()

    try:
        case.setUp()
        case.start()

        def uploads():
            api = case.http.application.test_client()
            n = 0
            while not done.is_set():
                if n % 2 == 0:
                    status = api.post('/api/v1/device/telemetry', headers=case.auth, json=dict(
                        boot_id=7, local_enable=True, stm32_online=True, estop=False,
                        armed=True, control_grant=case.msg['grant']))
                    assert status.status_code == 204
                frame = api.post('/api/v1/device/frame/1', data=image, headers=case.auth)
                assert frame.status_code == 204
                n += 1
                done.wait(.22)

        def vehicle():
            n = 1
            while not done.is_set():
                n += 1
                case.car.send(str(n).encode('ascii'))
                msg = json.loads(case.car.receive(timeout=1))
                assert msg['echo'] == n and msg['grant'] == case.msg['grant'], msg
                assert msg['ttl_ms'] > 0
                times.append(time.monotonic())
                commands.append(msg.get('left', 0))
                done.wait(.045)

        start(uploads)
        start(vehicle)
        begin = time.monotonic()
        n = 0
        while time.monotonic()-begin < seconds and not done.is_set():
            n += 1
            value = 80 if n % 18 < 13 else 0
            case.web.send(json.dumps(dict(case.msg, seq=n, left=value, right=value)))
            ack = json.loads(case.web.receive(timeout=1))
            assert ack['seq'] == n and ack['code'] == 204, ack
            case.msg['stamp'] = ack['stamp']
            done.wait(.065)
        done.set()
        for worker in workers:
            worker.join()
        if failures:
            raise failures[0]
        assert 0 in commands and 80 in commands
        assert case.state()['lease_owned']
        gaps = sorted(1000*(y-x) for x,y in zip(times,times[1:]))
        case.web.close()
        case.wait_lock('operator_disconnected')
        case.car.send(str(len(times)+2).encode('ascii'))
        assert json.loads(case.car.receive(timeout=1))['grant'] == 0
        print(json.dumps(dict(seconds=seconds, commands=n, samples=len(times),
            gap_p99_ms=round(gaps[math.ceil(.99*len(gaps))-1],1), gap_max_ms=round(max(gaps),1),
            gaps_over_120_ms=sum(x>=120 for x in gaps), locked_after_disconnect=True)))
    finally:
        done.set()
        for worker in workers:
            worker.join(timeout=2)
        case.doCleanups()


if __name__ == '__main__':
    parser = argparse.ArgumentParser()
    parser.add_argument('--seconds',type=int,default=15)
    run(max(2,parser.parse_args().seconds))

"""Read-only timing study for 9fadf25. No socket connections, no live credentials.
Run from repository root with the cloud test dependencies installed.
"""
from pathlib import Path
import csv
import sys
import unittest

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))
from cloud.test_robot_server import RobotServerTest
from cloud.robot_server import LEASE_SECONDS, IDLE_LEASE_SECONDS, VIDEO_FRESH

# Use only the original fixture helpers. Do not run the project's other tests here.
class Probe(unittest.TestCase):
    origin, browser_headers, device_headers, frame = (
        RobotServerTest.origin, RobotServerTest.browser_headers,
        RobotServerTest.device_headers, RobotServerTest.frame)
    for name in ('setUp','login','report','online','post','read','device_poll','arm','put_frame','drive'):
        locals()[name] = getattr(RobotServerTest, name)

    def test_motion_lease(self):
        self.online()
        g = self.arm()
        self.assertEqual(self.drive(g,1,50,50).status_code,204)
        self.now += .240
        self.assertEqual(self.device_poll()['grant'], g)
        self.now += .020
        state = self.read('/state').json
        self.assertTrue(state['device_online'])
        self.assertFalse(state['lease_owned'])
        self.assertIsNone(state['control_blocker'])
        self.assertEqual(self.drive(g,2,50,50).status_code,409)
        self.assertEqual(self.device_poll()['grant'],0)

    def test_idle_lease(self):
        self.online()
        g=self.arm()
        self.assertEqual(self.drive(g,1).status_code,204)
        self.now += .260
        self.assertEqual(self.device_poll()['grant'], g)
        self.now += .650
        self.assertEqual(self.device_poll()['grant'], 0)

    def test_frozen_camera(self):
        self.online()
        g=self.arm()
        for i in range(1,16):
            self.now=500.+i*.099
            self.report()
            self.assertEqual(self.drive(g,i,50,50).status_code,204)
            self.assertEqual(self.device_poll()['grant'],g)
        self.now=501.51
        self.report()
        self.assertEqual(self.device_poll()['grant'],0)
        state=self.read('/state').json
        self.assertTrue(state['device_online'])
        self.assertEqual(state['control_blocker'],'camera_stale')
        self.put_frame(1)
        self.assertEqual(self.drive(g,16,50,50).status_code,409)

    def test_return_path_budget(self):
        self.online()
        g=self.arm()
        self.assertEqual(self.drive(g,1,50,50).status_code,204)
        self.now+=.060
        ttl=self.device_poll()['ttl_ms']
        self.assertIn(ttl,(189,190))
        # Mirror cloud_support.h on the host, not running ESP32 firmware.
        self.assertLess(ttl-100, 100+40)

def timing_table():
    assert (LEASE_SECONDS,IDLE_LEASE_SECONDS,VIDEO_FRESH)==(.25,.9,1.5)
    # A = age of browser's latest accepted motion command at cloud poll handling.
    # First and next polls both take R ms. No additional MCU processing delays.
    with Path(__file__).with_name('timing.csv').open('w',encoding='utf-8-sig',newline='') as stream:
        w=csv.writer(stream)
        w.writerow(['车云HTTP往返毫秒','云端指令年龄毫秒','车端收到后剩余毫秒','下一次回复间隔毫秒','余量毫秒','本次判定'])
        for r in (30,50,60,70,80,90,100,110,120,150,180,190):
            for age in (0,30,60,90,120):
                left=250-age-r
                gap=r+40
                margin=left-gap
                result=('本次丢弃' if r>180 or left<=0 else
                        '下次回复前到期或临界' if margin<=0 else '尚有正余量')
                w.writerow([r,age,max(0,left) if r<=180 else 0,gap,margin,result])

if __name__=='__main__':
    tests=unittest.defaultTestLoader.loadTestsFromTestCase(Probe)
    if not unittest.TextTestRunner(verbosity=2).run(tests).wasSuccessful():
        sys.exit(1)
    timing_table()

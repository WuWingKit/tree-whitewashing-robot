from copy import deepcopy
from dataclasses import replace
import json
import tempfile
import threading
import time
import unittest
from urllib.request import Request,build_opener,ProxyHandler
from urllib.error import HTTPError
from pathlib import Path
from software.sensor_control.config import load_config,motion_errors,validate
from software.sensor_control.vision import Vision,Observation
from software.sensor_control.workflow import Workflow
from software.sensor_control.replay import fixture_config,fixture_status,fixture_image,replay
from software.sensor_control.transport import ControlSession
from software.sensor_control.runtime import App
from software.sensor_control.server import make_server


class PipelineTests(unittest.TestCase):
    def test_default_cannot_start(self):
        cfg=load_config();self.assertGreater(len(motion_errors(cfg)),4)
        with self.assertRaises(ValueError): Workflow(cfg).start(0,fixture_status())
        for value in (float("nan"),float("inf"),-1):
            bad=deepcopy(cfg);bad["alignment"]["max_duty"]=value
            with self.assertRaises(ValueError): validate(bad)

    def test_actual_vision_brown_white_blank(self):
        cfg=fixture_config();v=Vision(cfg)
        brown,_=v.analyze(fixture_image(False),"work",1,0)
        white,_=v.analyze(fixture_image(True),"work",2,.1)
        self.assertTrue(brown.detected);self.assertEqual(brown.classification,"needs")
        self.assertTrue(white.detected);self.assertEqual(white.classification,"done")
        blank=fixture_image();blank[:]=(100,125,20)
        empty,_=v.analyze(blank,"work",3,.2);self.assertFalse(empty.detected)
        self.assertLess(abs(brown.center_error),.01)

    def test_raw_jpeg_color_correction_matches_camera_baseline(self):
        image=fixture_image();vision=Vision(fixture_config())
        corrected=vision.correct(image[:,:,::-1],"front")
        self.assertTrue((corrected==image).all())

    def test_complete_cycle_fault_and_skip(self):
        normal=replay();self.assertEqual(normal["result"]["state"],"DONE")
        self.assertGreater(normal["result"]["after"],normal["result"]["before"])
        fault=replay(inject_fault=True);self.assertEqual(fault["result"]["state"],"FAULT")
        skipped=replay(already_white=True);self.assertEqual(skipped["result"]["state"],"SKIPPED")
        self.assertNotIn("SPRAYING",[e["state"] for e in skipped["events"]])

    def test_cached_frames_and_stale_frames_cannot_confirm(self):
        cfg=fixture_config();w=Workflow(cfg);s=fixture_status();w.start(0,s)
        obs=Observation("front",1,0,True,classification="needs")
        for t in (.1,.2,.3,.4): w.tick(t,s,obs)
        self.assertEqual(w.state,"SEARCH")
        self.assertEqual(w.count,1)
        result=w.tick(3.1,s,obs);self.assertEqual(w.state,"FAULT")
        self.assertEqual(result.actions[0]["kind"],"stop")

    def test_camera_loss_during_spray_stops_without_switch_grace(self):
        w=Workflow(fixture_config());w.role="work";w._state("SPRAYING",0)
        obs=Observation("work",1,0,True,classification="needs")
        result=w.tick(.7,fixture_status(),obs)
        self.assertEqual(w.state,"FAULT");self.assertEqual(result.actions[0]["kind"],"stop")

    def test_control_ack_must_match_operation(self):
        w=Workflow(fixture_config());s=fixture_status();w.role="work";w._state("CLOSING",0)
        w.command_accepted(44);s["clamp"].update(report_seq=43,holding=True,pulse_us=1600)
        obs=Observation("work",2,2.,True,classification="needs")
        result=w.tick(2,s,obs);self.assertEqual(w.state,"CLOSING");self.assertFalse(result.actions)
        s["clamp"]["report_seq"]=44;result=w.tick(2.1,s,replace(obs,frame_seq=3,captured_at=2.1))
        self.assertEqual(w.state,"SPRAYING");self.assertEqual(result.actions[0]["spray"],1)

    def test_worker_failure_cannot_keep_last_drive_alive(self):
        class FakeHTTP:
            def __init__(self): self.requests=[]
            def request(self,path,params=None,timeout=.2):
                self.requests.append((path,params));return {"token":9} if path=="/api/arm" else {"accepted":True}
        http=FakeHTTP();control=ControlSession(http)
        try:
            control.arm();control.desired(50,50,supervised=True)
            time.sleep(.4)
            self.assertEqual(control.token,0);self.assertEqual(control.drive,(0,0))
            self.assertTrue(any(path=="/api/stop" for path,_ in http.requests))
        finally: control.close()

    def test_observer_shutdown_sends_no_robot_command(self):
        class FakeHTTP:
            def __init__(self): self.requests=[]
            def request(self,path,params=None,timeout=.2): self.requests.append(path);return {}
        http=FakeHTTP();control=ControlSession(http);control.close()
        self.assertFalse(http.requests)

    def test_localhost_server_observe_does_not_arm_and_rejects_csrf(self):
        with tempfile.TemporaryDirectory() as tmp:
            app=App(output=tmp);server=make_server(app,0)
            worker=threading.Thread(target=server.serve_forever,daemon=True);worker.start()
            base=f"http://127.0.0.1:{server.server_port}"
            opener=build_opener(ProxyHandler({}))
            try:
                with opener.open(base+"/api/status") as response: data=json.load(response)
                self.assertFalse(data["connected"]);self.assertFalse(data["pc_armed"])
                request=Request(base+"/api/command",data=b'{"action":"start"}',headers={"Content-Type":"application/json"})
                with self.assertRaises(HTTPError) as caught: opener.open(request)
                self.assertEqual(caught.exception.code,403)
            finally: server.shutdown();server.server_close();app.close();worker.join()

    def test_saved_axis_reference_is_not_reused_on_restart(self):
        with tempfile.TemporaryDirectory() as tmp:
            path=Path(tmp)/"config.json";path.write_text(json.dumps(fixture_config()),encoding="utf-8")
            app=App(path,output=tmp)
            try: self.assertFalse(app.cfg["motion"]["axis_reference_confirmed"])
            finally: app.close()


if __name__=="__main__": unittest.main()

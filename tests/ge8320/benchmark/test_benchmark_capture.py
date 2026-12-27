import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from benchmark_capture import *

GL='''GL_RENDERER: zink (PowerVR GE8320)\n[build] use-vbo=false: FPS: 33 FrameTime: 30.3 ms\n[texture] texture-filter=linear: FPS: 50 FrameTime: 20 ms\n glmark2 Score: 41\n'''
VK='''Device Name: PowerVR GE8320\n[vertex] device-local=true: FPS: 42 FrameTime: 23.8 ms\nvkmark Score: 42\n'''
class TestCapture(unittest.TestCase):
    def test_plan(self):
        plan=make_plan('both',800,600,8,2)
        self.assertEqual([x['api'] for x in plan],['gl','vk','gl','vk'])
        self.assertEqual(plan[0]['timeout_s'],100); self.assertIn('800x600',plan[0]['cmd']); self.assertIn('cube:duration=8',plan[1]['cmd'])
        with self.assertRaises(ValueError):make_plan('gl',0,600,8,1)
    def test_env(self):
        base={'VK_ICD_FILENAMES':'old','VK_ADD_DRIVER_FILES':'old','GALLIUM_DRIVER':'llvmpipe','LIBGL_ALWAYS_SOFTWARE':'1','WAYLAND_DISPLAY':'wayland-0'}
        gl=env_for('gl',Path('/safe/icd.json'),base);vk=env_for('vk',Path('/safe/icd.json'),base)
        self.assertEqual(gl['GALLIUM_DRIVER'],'zink'); self.assertNotIn('GALLIUM_DRIVER',vk);self.assertNotIn('VK_ICD_FILENAMES',gl);self.assertNotIn('LIBGL_ALWAYS_SOFTWARE',gl);self.assertEqual(vk['WAYLAND_DISPLAY'],'wayland-0')
        self.assertEqual(base['GALLIUM_DRIVER'],'llvmpipe')
    def test_gl_parse(self):
        r=parse_log('gl',GL);self.assertEqual(r['renderer_status'],'expected_name');self.assertEqual(r['score'],41);self.assertEqual(r['scenes'][0]['frametime_ms'],30.3)
    def test_vk_parse(self):
        r=parse_log('vk',VK);self.assertEqual(r['renderer_status'],'expected_name');self.assertEqual(r['score'],42);self.assertEqual(r['scenes'][0]['fps'],42)
    def test_filter_software(self):
        self.assertEqual(parse_log('gl',GL.replace('PowerVR GE8320','llvmpipe'))['renderer_status'],'software')
        self.assertEqual(parse_log('vk','vkmark Score: 42')['renderer_status'],'unreported')
        self.assertEqual(parse_log('gl','GL_RENDERER: PowerVR GE8320')['renderer_status'],'unverified_name')
    def test_aggregate(self):
        common={'returncode':0,'timed_out':False,'renderer_status':'expected_name'}
        runs=[dict(common,api='gl',score=40),dict(common,api='gl',score=44),dict(common,api='vk',score=120),dict(common,api='gl',score=500,renderer_status='software'),dict(common,api='vk',score=800,timed_out=True)]
        s=aggregate(runs);self.assertEqual(s['gl']['score_median'],42);self.assertEqual(s['gl']['total_runs'],3);self.assertEqual(s['vk']['valid_named_hw_runs'],1);self.assertEqual(s['vk']['score_median'],120)
    def test_telemetry_fake(self):
        with tempfile.TemporaryDirectory() as t:
            root=Path(t); g=root/'devices/platform/13000000.mfg_doma';g.mkdir(parents=True);(g/'gpu_busy_percent').write_text('34\n'); h=root/'hwr';h.write_text('5')
            r=telemetry(root,h); self.assertEqual(r['devices/platform/13000000.mfg_doma/gpu_busy_percent'],34);self.assertEqual(r['hwr_counter'],5)
            h.write_text('not scalar');self.assertIsNone(telemetry(root,h)['hwr_counter'])
    def test_fake_process_capture(self):
        with tempfile.TemporaryDirectory() as t:
            root=Path(t); h=root/'hwr';h.write_text('4')
            c={'api':'gl','repeat':1,'cmd':[sys.executable,'-c',f'print({GL!r}); from pathlib import Path; Path({str(h)!r}).write_text("5")'],'timeout_s':2}
            r=run_case(c,root,os.environ,0.05,root,h);self.assertEqual(r['returncode'],0);self.assertEqual(r['hwr_delta'],1);self.assertEqual(r['score'],41);self.assertTrue((root/'gl-01.log').is_file());self.assertTrue((root/'gl-01.telemetry.jsonl').is_file())
    def test_timeout_fake(self):
        with tempfile.TemporaryDirectory() as t:
            root=Path(t);c={'api':'vk','repeat':1,'cmd':[sys.executable,'-c','import time;time.sleep(10)'],'timeout_s':0.15}
            r=run_case(c,root,os.environ,0.03,root);self.assertTrue(r['timed_out']);self.assertNotEqual(r['returncode'],0)
    def test_icd_hash(self):
        with tempfile.TemporaryDirectory() as t:
            root=Path(t); lib=root/'fake.so';lib.write_bytes(b'fake');manifest=root/'icd.json';manifest.write_text(json.dumps({'ICD':{'library_path':'fake.so','api_version':'1.3.0'}}));r=icd_info(manifest);self.assertEqual(r['library_sha256'],sha(lib));self.assertEqual(r['api_version'],'1.3.0')
if __name__=='__main__':unittest.main(verbosity=2)

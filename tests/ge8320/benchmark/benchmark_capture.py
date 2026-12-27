#!/usr/bin/env python3
"""Owner-operated benchmark capture. Dry plan by default; no sysfs writes or installation."""
import argparse
from collections import defaultdict
from datetime import datetime, timezone
import hashlib
import json
import os
from pathlib import Path
import re
import signal
import statistics
import subprocess
import time

SCENES = {'gl': ('build', 'texture', 'shading', 'bump', 'desktop'),
          'vk': ('vertex', 'texture', 'shading', 'desktop', 'cube')}
ICD_FLAGS = ('VK_DRIVER_FILES', 'VK_ICD_FILENAMES', 'VK_ADD_DRIVER_FILES')
RENDERER = re.compile(r'^\s*(GL_RENDERER|Device Name)\s*:\s*(.+?)\s*$', re.I | re.M)
SCORE = re.compile(r'^\s*(?:glmark2(?:-es2)?|vkmark)\s+Score\s*:\s*(\d+(?:\.\d+)?)\s*$', re.I | re.M)
SCENE = re.compile(r'^\s*\[([^\]\r\n]+)\].*?\bFPS\s*:\s*(\d+(?:\.\d+)?)(?:.*?\bFrameTime\s*:\s*(\d+(?:\.\d+)?)\s*ms)?', re.M | re.I)
SOFTWARE = re.compile(r'llvmpipe|lavapipe|softpipe|SwiftShader|software rasterizer', re.I)
PVR = re.compile(r'PowerVR|GE8320|Rogue|\bIMG\b', re.I)


def make_plan(api, width, height, seconds, repeats):
    if api not in ('gl', 'vk', 'both') or not (64 <= width <= 4096 and 64 <= height <= 4096 and 1 <= seconds <= 60 and 1 <= repeats <= 10):
        raise ValueError('invalid api, dimensions, duration, or repeat count')
    apis = ('gl','vk') if api == 'both' else (api,)
    result = []
    for n in range(1, repeats+1):
        for a in apis:
            cmd = ['glmark2-es2-wayland','-s', f'{width}x{height}'] if a == 'gl' else ['vkmark','--winsys','wayland','--size',f'{width}x{height}']
            for scene in SCENES[a]:
                cmd += ['-b',f'{scene}:duration={seconds}']
            result.append({'api':a,'repeat':n,'cmd':cmd,'timeout_s':len(SCENES[a])*seconds+60})
    return result


def env_for(api, icd, base):
    env = dict(base)
    for key in ICD_FLAGS + ('LIBGL_ALWAYS_SOFTWARE','GALLIUM_DRIVER','MESA_LOADER_DRIVER_OVERRIDE'):
        env.pop(key,None)
    env.update(VK_DRIVER_FILES=str(icd),PVR_I_WANT_A_BROKEN_VULKAN_DRIVER='1',PVR_T220_ENABLE_RENDER='1')
    if api == 'gl':
        env.update(MESA_LOADER_DRIVER_OVERRIDE='zink',GALLIUM_DRIVER='zink')
    return env


def parse_log(api, log):
    names = [n.strip() for _,n in RENDERER.findall(log)]
    score = SCORE.findall(log)
    scenes = [{'name':name,'fps':float(fps),'frametime_ms':float(ft) if ft else None} for name,fps,ft in SCENE.findall(log)]
    if not names:
        renderer_status='unreported'
    elif any(SOFTWARE.search(n) for n in names):
        renderer_status='software'
    elif all(PVR.search(n) and (api != 'gl' or re.search(r'\bzink\b', n,re.I)) for n in names):
        renderer_status='expected_name'
    else:
        renderer_status='unverified_name'
    return {'renderers':names,'renderer_status':renderer_status,'score':float(score[-1]) if score else None,'scenes':scenes}


def aggregate(results):
    groups=defaultdict(list)
    for r in results:
        if r['returncode'] == 0 and not r['timed_out'] and r['renderer_status']=='expected_name' and r['score'] is not None:
            groups[r['api']].append(r['score'])
    output = {}
    for api in ('gl','vk'):
        rows = [r for r in results if r['api']==api]
        vals = groups[api]
        if rows:
            output[api] = {'valid_named_hw_runs':len(vals),'total_runs':len(rows),'score_median':statistics.median(vals) if vals else None,'score_min':min(vals) if vals else None,'score_max':max(vals) if vals else None}
    return output


def read_number(path):
    try:
        raw = path.read_text(encoding='utf-8')[:64].strip()
        return int(raw) if re.fullmatch(r'-?\d+',raw) else None
    except (OSError,ValueError,UnicodeError):
        return None


def telemetry(sysroot=Path('/sys'), hwr_path=None):
    data={}
    gpu=sysroot/'devices/platform/13000000.mfg_doma'
    patterns=[(gpu,'gpu_busy_percent'),(gpu,'hwmon*/temp1_input'),(gpu,'hwmon*/freq1_input'),(gpu,'hwmon*/freq2_input'),(gpu,'hwmon/hwmon*/temp1_input'),(gpu,'hwmon/hwmon*/freq1_input'),(gpu,'hwmon/hwmon*/freq2_input'),(sysroot/'class/thermal','thermal_zone*/temp'),(sysroot/'devices/system/cpu/cpufreq','policy*/scaling_cur_freq')]
    for root, pattern in patterns:
        for path in sorted(root.glob(pattern)):
            v=read_number(path)
            if v is not None:
                data[str(path.relative_to(sysroot))]=v
    if hwr_path is not None:
        data['hwr_counter']=read_number(hwr_path)
    return data


def sha(path):
    d=hashlib.sha256()
    with path.open('rb') as f:
        for chunk in iter(lambda:f.read(65536),b''):
            d.update(chunk)
    return d.hexdigest()


def icd_info(icd):
    data=json.loads(icd.read_text())
    name=data.get('ICD',{}).get('library_path')
    path=Path(name) if isinstance(name,str) else None
    if path is not None and not path.is_absolute():
        path=icd.parent/path
    return {'manifest_sha256':sha(icd),'library_path':str(path) if path else None,'library_sha256':sha(path) if path and path.is_file() else None,'api_version':data.get('ICD',{}).get('api_version')}


def run_case(case, directory, env, sample, sysroot=Path('/sys'), hwr_path=None):
    prefix=directory/f"{case['api']}-{case['repeat']:02d}"
    before=telemetry(sysroot,hwr_path)
    t0=time.monotonic(); timed_out=False
    with prefix.with_suffix('.log').open('wb') as log, prefix.with_suffix('.telemetry.jsonl').open('w') as tele:
        p=subprocess.Popen(case['cmd'],stdout=log,stderr=subprocess.STDOUT,env=env,start_new_session=True)
        try:
            while p.poll() is None:
                t=time.monotonic(); tele.write(json.dumps({'elapsed_s':round(t-t0,3),'values':telemetry(sysroot,hwr_path)})+'\n'); tele.flush()
                if t-t0 >= case['timeout_s']:
                    timed_out=True
                    break
                time.sleep(min(sample,max(0,case['timeout_s']-(t-t0))))
        finally:
            if p.poll() is None:
                try:
                    os.killpg(p.pid,signal.SIGTERM)
                    p.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    os.killpg(p.pid,signal.SIGKILL)
                except ProcessLookupError:
                    pass
            p.wait()
    after=telemetry(sysroot,hwr_path)
    a,b=before.get('hwr_counter'),after.get('hwr_counter')
    delta=b-a if isinstance(a,int) and isinstance(b,int) and 0<=a<=b else None
    hwr_status='not_provided' if hwr_path is None else 'valid' if delta is not None else 'reset_or_unreadable'
    text=prefix.with_suffix('.log').read_text(encoding='utf-8',errors='replace')
    return {**case,'returncode':p.returncode,'timed_out':timed_out,'elapsed_s':round(time.monotonic()-t0,3),'telemetry_before':before,'telemetry_after':after,'hwr_delta':delta,'hwr_status':hwr_status,**parse_log(case['api'],text)}


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--api',choices=('gl','vk','both'),default='both')
    p.add_argument('--width',type=int,default=800);p.add_argument('--height',type=int,default=600)
    p.add_argument('--seconds',type=int,default=8);p.add_argument('--repeats',type=int,default=3)
    p.add_argument('--sample',type=float,default=1.0);p.add_argument('--icd',type=Path)
    p.add_argument('--label');p.add_argument('--output',type=Path);p.add_argument('--hwr-counter',type=Path)
    p.add_argument('--run',action='store_true');p.add_argument('--confirm-tested-icd',action='store_true')
    ns=p.parse_args()
    try: plan=make_plan(ns.api,ns.width,ns.height,ns.seconds,ns.repeats)
    except ValueError as e: p.error(str(e))
    if not ns.run:
        print(json.dumps({'dry_run':True,'plan':plan},indent=2));return
    if not(ns.confirm_tested_icd and ns.icd and ns.icd.is_file() and ns.label and ns.output and 0.25<=ns.sample<=10):
        p.error('--run requires --confirm-tested-icd, existing --icd, --label, new --output and sample 0.25-10s')
    icd=ns.icd.resolve();info=icd_info(icd)
    ns.output.mkdir(parents=True,exist_ok=False)
    metadata={'label':ns.label,'started_utc':datetime.now(timezone.utc).isoformat(),'kernel':os.uname().release,'architecture':os.uname().machine,'icd':info,'plan':plan,'notes':['GL and VK workloads differ; compare each API only against the same config/build and thermal conditions. Renderer name is evidence, not independent proof of hardware execution. No cache clearing or clock writes. Firmware recovery may occur despite successful exit.']}
    (ns.output/'metadata.json').write_text(json.dumps(metadata,indent=2))
    results=[]
    for case in plan:
        result=run_case(case,ns.output,env_for(case['api'],icd,os.environ),ns.sample,hwr_path=ns.hwr_counter)
        results.append(result)
        (ns.output/'results.json').write_text(json.dumps({'runs':results,'summary':aggregate(results)},indent=2))
        if result['returncode']!=0 or result['timed_out'] or result['renderer_status']!='expected_name' or (result['hwr_delta'] or 0)>0 or result['hwr_status']=='reset_or_unreadable':
            print('Stopped after failed or unverified renderer/benchmark/recovery; inspect output.'); return 1
    return 0

if __name__=='__main__': raise SystemExit(main() or 0)

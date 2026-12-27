#!/usr/bin/env python3
"""Offline single-process T220_GPU_TRACE report, no GPU or device access."""
import argparse
from collections import Counter, defaultdict
import json
import math
import re
from pathlib import Path

NUMBER = re.compile(r"\b([A-Za-z_][A-Za-z_0-9]*)=(-?\d+)(?![\w.])")
LINE = re.compile(r"^(\d+)\s+(.*)$")


def stats(values):
    if not values:
        return None
    ordered = sorted(values)
    def quantile(p):
        index = max(0, math.ceil(p * len(ordered)) - 1)
        return round(ordered[index] / 1000, 3)
    return {"n": len(values), "p50_ms": quantile(.50), "p95_ms": quantile(.95),
            "p99_ms": quantile(.99), "max_ms": round(ordered[-1] / 1000, 3),
            "mean_ms": round(sum(ordered) / len(ordered) / 1000, 3)}


def report(lines, hwr_before=None, hwr_after=None):
    counts = Counter()
    samples = defaultdict(list)
    last_ts = last_success = None
    for line in lines:
        if not line.strip():
            continue
        m = LINE.match(line.strip())
        if not m:
            counts['unparsed_lines'] += 1
            continue
        ts, event = int(m[1]), m[2]
        if last_ts is not None and ts < last_ts:
            counts['timestamp_regression'] += 1
            last_success = None
        elif last_ts is not None and ts == last_ts:
            counts['equal_timestamp'] += 1
        last_ts = ts
        counts['parsed_lines'] += 1
        nums = {k:int(v) for k,v in NUMBER.findall(event)}
        duration = nums.get('dt_us')
        category = None
        if event.startswith('flush mode='):
            mode = event.split()[1].split('=',1)[1]
            category = 'flush_' + mode
            if 'FALLBACK_FINISH' in event:
                category = 'flush_fallback_finish'
                counts['fence_creation_fallbacks'] += 1
            elif 'fence_fd=' in event:
                counts['fences_created'] += 1
        elif event.startswith('finish_direct '):
            category = 'finish_direct'
        elif event.startswith('texsubimage '):
            category = 'texture_upload'
            if nums.get('w',0)>0 and nums.get('h',0)>0:
                counts['texture_pixels_uploaded'] += nums['w'] * nums['h']
        elif event.startswith('atomic_commit_result '):
            counts['atomic_commit_results'] += 1
            ret = nums.get('ret')
            category = 'commit_success' if ret == 0 else 'commit_failed'
            counts['commit_successes' if ret==0 else 'commit_failures'] += 1
            if ret == 0:
                if last_success is not None and ts > last_success:
                    samples['successful_commit_completion_interval'].append(ts-last_success)
                last_success = ts
            else:
                last_success = None
        elif event.startswith('atomic_commit fallback_wait '):
            category = 'fallback_fence_wait'
            counts['fallback_waits'] += 1
            if nums.get('ret') != 0:
                counts['fallback_wait_failures'] += 1
                last_success = None
        elif event.startswith('atomic_commit test_or_modeset '):
            if 'fence_wait' in event:
                category = 'modeset_fence_wait'
                counts['modeset_fence_waits'] += 1
                if nums.get('ret') != 0:
                    counts['modeset_fence_wait_failures'] += 1
            else:
                category = 'modeset_finish'
                duration = nums.get('glFinish_real_dt_us')
            last_success = None
        elif event.startswith('atomic_commit '):
            if nums.get('add_rc',0)<0:
                counts['add_property_failures'] += 1
            if 'sin_valla_o_sin_prop' in event and nums.get('fence_fd',-1)>=0:
                counts['pending_fence_without_property'] += 1
        elif event.startswith('DEGRADE '):
            counts['degradations'] += 1
        elif event.startswith('EBUSY '):
            counts['ebusy_events'] += 1
        elif event.startswith('FORZADO '):
            counts['forced_minimum_work'] += 1
        if category is not None:
            if duration is not None and duration >= 0:
                samples[category].append(duration)
            else:
                counts['invalid_or_missing_duration'] += 1
    warnings = ['Commit completion intervals are submission-side timings, NOT panel frame time or displayed FPS. Use one process/session per trace.']
    if counts['timestamp_regression']:
        warnings.append('Timestamp regression/reset detected; intervals crossing it were excluded. Mixed sessions cannot be reliably separated.')
    if hwr_before is None or hwr_after is None:
        hwr_delta = None
    elif hwr_before < 0 or hwr_after < hwr_before:
        hwr_delta = None
        warnings.append('HWR counter reset or invalid value; do not compare these counters.')
    else:
        hwr_delta = hwr_after-hwr_before
    return {'counts':dict(sorted(counts.items())), 'timings':{k:stats(v) for k,v in sorted(samples.items())}, 'hwr_delta':hwr_delta, 'warnings':warnings}


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('trace',type=Path)
    ap.add_argument('--hwr-before',type=int)
    ap.add_argument('--hwr-after',type=int)
    ns=ap.parse_args()
    with ns.trace.open(encoding='utf-8',errors='replace') as f:
        print(json.dumps(report(f,ns.hwr_before,ns.hwr_after),indent=2,ensure_ascii=False))

if __name__ == '__main__': main()

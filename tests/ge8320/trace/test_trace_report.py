import unittest
from trace_report import report, stats

class TestTrace(unittest.TestCase):
    def test_percentiles(self):
        a=stats([1000,2000,3000,4000,5000]); self.assertEqual(a['p50_ms'],3); self.assertEqual(a['p95_ms'],5)
    def test_empty(self):
        self.assertEqual(report([])['timings'],{}); self.assertIsNone(report([])['hwr_delta'])
    def test_normal(self):
        r=report(['1000 flush mode=fence fence_fd=5 dt_us=100','1200 atomic_commit fence_fd=5 add_rc=0 flags_in=0x200','1500 atomic_commit_result ret=0 dt_us=200','2000 flush mode=fence fence_fd=7 dt_us=80','2500 atomic_commit_result ret=0 dt_us=300'],4,5)
        self.assertEqual(r['counts']['fences_created'],2); self.assertEqual(r['hwr_delta'],1); self.assertEqual(r['timings']['successful_commit_completion_interval']['p50_ms'],1)
    def test_errors(self):
        r=report(['100 atomic_commit sin_valla_o_sin_prop fence_fd=7 prop_id=-1','200 atomic_commit fallback_wait ret=-110 dt_us=100','300 DEGRADE test','400 EBUSY count=1','500 atomic_commit_result ret=-16 dt_us=5','600 flush mode=fence FALLBACK_FINISH seguidos=1 total=1 dt_us=45','oops'],8,2)
        self.assertEqual(r['counts']['pending_fence_without_property'],1); self.assertEqual(r['counts']['fallback_wait_failures'],1); self.assertEqual(r['counts']['ebusy_events'],1); self.assertEqual(r['counts']['fence_creation_fallbacks'],1); self.assertEqual(r['counts']['unparsed_lines'],1); self.assertIsNone(r['hwr_delta'])
    def test_segments(self):
        r=report(['1000 atomic_commit_result ret=0 dt_us=1','2000 atomic_commit_result ret=0 dt_us=2','100 atomic_commit_result ret=0 dt_us=3','200 atomic_commit_result ret=-1 dt_us=4','300 atomic_commit_result ret=0 dt_us=5','400 atomic_commit test_or_modeset flags=0x100 glFinish_real_dt_us=12','500 atomic_commit_result ret=0 dt_us=6'])
        self.assertEqual(r['timings']['successful_commit_completion_interval']['n'],1); self.assertEqual(r['counts']['timestamp_regression'],1); self.assertEqual(r['timings']['modeset_finish']['max_ms'],.012)
    def test_equal_timestamp(self):
        r=report(['1000 atomic_commit_result ret=0 dt_us=1','1000 flush mode=fence fence_fd=7 dt_us=1','2000 atomic_commit_result ret=0 dt_us=1'])
        self.assertEqual(r['counts']['equal_timestamp'],1); self.assertEqual(r['timings']['successful_commit_completion_interval']['p50_ms'],1); self.assertEqual(len(r['warnings']),1)
    def test_modeset_fence_v2(self):
        r=report(['100 atomic_commit test_or_modeset fence_wait ret=0 dt_us=500','200 atomic_commit test_or_modeset fence_wait ret=-110 dt_us=1000'])
        self.assertEqual(r['counts']['modeset_fence_waits'],2);self.assertEqual(r['counts']['modeset_fence_wait_failures'],1);self.assertEqual(r['timings']['modeset_fence_wait']['max_ms'],1)
    def test_add_failure(self):
        r=report(['100 atomic_commit fence_fd=9 add_rc=-12 flags_in=0x200 flags_out=0x200 n_flushes_desde_ultimo_commit=2','200 texsubimage w=10 h=20 dt_us=1000','300 finish_direct dt_us=-1'])
        self.assertEqual(r['counts']['add_property_failures'],1); self.assertEqual(r['counts']['texture_pixels_uploaded'],200); self.assertEqual(r['counts']['invalid_or_missing_duration'],1)

if __name__=='__main__': unittest.main(verbosity=2)

# GE8320 / SM-T220: experimental fence v2 and regression suite

**Experimental branch only; not installed or validated on a physical T220.** The change is applied to `userspace/gpu/libt220gpu-vallas.c` on this branch; do not apply the handoff patch a second time. Main is unchanged. No installer, clock, kernel, firmware, recovery guard or production shim is modified.

## Scope

- The normal native-fence asynchronous path is retained; if IN_FENCE_FD cannot be added, wait with a deadline and check sync_file member status before committing. Errors/timeouts reject the frame and fall back to the existing conservative process mode. TEST_ONLY and modeset verify their pending fence, too.
- `tiles/AUDIT.md`: source audit and A/B/C experiment for empty-tile processing in the Mesa fork. No Mesa modifications here; preserve 8340c9d and do not remove the dummy primitive.
- `visual-v2/` and `mrt/`: exact pixel and depth reference harnesses; `visual/` preserves the initial simpler test. GLSL and embedded SPIR-V included.
- `trace/` and `benchmark/`: offline trace analysis and explicitly owner-operated benchmark capture.

## Verified evidence

From sm-t220-linux main 00bd0e2a4595cdb53cd8dd52e33b69cec0bf8687; img-pvr t220-winsys-113 c1965639bb2c6f32ec64f02b2d6003926da08206.

- Fence wrapper **19/19** mock cases, native shared object compiled with strict warnings, test with UBSan.
- Empty-tile selection **23/23** host cases (actual predicate extracted from pinned source; not firmware).
- CPU reference Vulkan: **54/54** geometry/depth and **24/24** MRT cases. 13,378,404 defined RGBA8 pixels and 580 D16 samples matched. Negative controls fail when a draw/readback is removed; repeat with Khronos validation layer loaded showed no validation errors. This validates the test/oracle, not the GE8320.
- **8/8** trace and **10/10** benchmark Python tests. Historical synthetic/reference logs included. No on-device FPS/HWR measurements for this branch.

## Build and offline checks

Run from this directory:

```sh
sh fence-v2/run_mock.sh
python3 tiles/run_predicate.py --mesa /path/to/img-pvr
(cd trace && python3 -m unittest -v)
(cd benchmark && python3 -m unittest -v)
sh run_cpu_reference.sh /absolute/path/to/trusted-CPU-only-icd.json
```

C11 compiler, Linux sync_file UAPI headers, Vulkan headers/loader, UBSan and Python 3 needed. CPU reference uses an explicitly pinned CPU-only ICD; see the per-directory README files. No dependencies installed automatically.

To build the experimental candidate without installing it, from repository root:

```sh
cc -std=c11 -O2 -Wall -Wextra -Werror -fPIC -shared \
    userspace/gpu/libt220gpu-vallas.c -ldl -pthread \
    -o libt220gpu-vallas.jarana.so
```

This only builds the shared object. On the tablet, the existing phoc wrapper reads the installed experimental library when its fence mode is enabled. Do not replace or enable it blindly. Review with the device owner; retain the original library and rollback path, verify exact kernel sync_file semantics, check HWR before and after each case, and stop on any error, timeout, mismatch or HWR increase. Do not use the installation script solely to test this candidate. Concurrent producers, multiple EGL contexts, and reuse of numeric DRM fd across device generations remain unverified.

For the independent offscreen hardware tests, compile the harnesses as documented in visual-v2/README.md and mrt/README.md. They require one pinned working ICD, explicit hardware mode and one named case per invocation. See benchmark/PROTOCOL.md and tiles/AUDIT.md. Keep existing recovery guards enabled. Do not compare GL/VK scores from different scenes.

QEMU ARM64 and Lavapipe CPU are not accurate GE8320 emulation; no physical GPU performance claim is made.

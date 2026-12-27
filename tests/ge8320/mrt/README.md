# MRT color regressions (two independent render targets)

This is a separate test program using the reference harness's Vulkan context, helpers and vertex shader from ../visual-v2, and its own two-output fragment shader. Tests both classic renderpass and dynamic rendering with distinct nonuniform initial patterns and distinct output colors. 12 named cases:
- LOAD/LOAD empty full and offset passes; sparse shader draw; small and tablet-size framebuffer;
- both attachments drawn with identical R/A-only write masks (no independentBlend feature required);
- LOAD/CLEAR empty and draw, including partial renderArea and masked writes, and CLEAR/LOAD;
- LOAD/DONT_CARE with fully overwriting draw. The second attachment's undefined pixels are deliberately excluded from comparison, including outside the written rectangle (a conservative oracle).

Both STORE operations are enabled. Each target has its own upload and inverse-prefilled readback buffer. Exact RGBA8 comparison covers both attachments independently. Removing the copy from target 1 is a verified negative control: first empty case fails 4096 pixels, proving the second target is actually checked.

## Verification
On CPU-only Lavapipe Vulkan reference implementation, strict C11 -Werror + UBSan:
- **24/24 cases pass**, 4,596,848 defined attachment pixels compared exactly, 39,576 undefined attachment pixels skipped per full run.
- Same 24/24 with Khronos validation layer proven loaded, no validation error/VUID/sync-hazard observed.
- Negative mutant intentionally omitting second copy exits 1; no hardware results.

## Build and owner-operated test
Keep this directory adjacent to visual-v2. Standard Vulkan loader + headers:
```sh
cc -std=c11 -O2 -Wall -Wextra -Werror mrt_readback.c -lvulkan -o mrt_readback
./mrt_readback   # dry plan, no Vulkan calls
```
Source for the MRT fragment is mrt.frag; binary mrt.frag.spv and embedded mrt_shader.inc included. Use glslangValidator -V --target-env vulkan1.0 mrt.frag -o mrt.frag.spv to regenerate, then convert its little-endian 32-bit words to the C array (see ../visual-v2/embed_spirv.py for analogous code).

As with prior harness, --software requires a CPU device from one pinned ICD. Hardware mode requires explicit `--confirm-tested-icd DEVICE_PREFIX legacy|dynamic CASE` and one pinned manifest; one case per process. Before each owner-authorized test, verify ICD/version and HWR baseline, after it check HWR and stop on any error, timeout, mismatch or increased HWR. Do not modify clocks or recovery. See ../tiles/AUDIT.md for A/B/C variant controls.

This is not a conformance suite, GE8320 emulation, hardware proof or performance benchmark. Missing coverage includes combined packed depth/stencil, merged legacy subpasses, real firmware partial renders and Zink-specific workloads.

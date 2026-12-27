# Tile readback v2: draw, clip, cull and depth

Supersedes the first independent CPU-reference regression harness, but does not change the driver. Builds from `tile_readback_v2.c` and generated `shaders.inc`. GLSL source and SPIR-V are included. V2 keeps the first 13 cases and adds 14:
- ordinary vertex + fragment shader draw with small viewport and scissor at origin/offset or a tiny target;
- full primitive rejected by clip volume (all vertices offset beyond +X) or both faces culled; expected unchanged patterned image;
- D16 LOAD, store DONT_CARE, depth compare LESS with initial depth 0.75 (pass) and 0.25 (reject) at vertex depth 0.5, including offset renderArea;
- D16 LOAD/STORE and writes at 1×1 and 17×17, testing retained depth via separate readback with ±1 D16 code tolerance as well as exact color pixels. These are legal small workloads, not GPU exhaustion tests.

Both legacy renderpass and dynamic rendering are exercised. Full RGBA8 image compared exactly, D16 retained depth compared separately. CPU-only Lavapipe: **54/54**, 8,781,556 color pixels and 580 depth samples per complete run, zero mismatches. Repeated with Khronos validation layer loaded; no validation error, VUID, or synchronization hazard reported. No assertion about hardware/firmware accuracy or performance.

Negative tests: omitting vkCmdDraw gives 437 mismatching pixels on legacy draw-sparse; omitting depth copy-back yields one mismatch on legacy depth-store-tiny although its color is correct. Both exit 1. First version separately verified missing color copy.

## Compile and dry run
```sh
cc -std=c11 -O2 -Wall -Wextra -Werror tile_readback_v2.c -lvulkan -o tile_readback_v2
./tile_readback_v2
```
In the cloud lab the Vulkan headers come from the pinned checkout, and host loader from `-l:libvulkan.so.1`; tested with UBSan. To regenerate shader header, use trusted glslangValidator:
```sh
glslangValidator -V --target-env vulkan1.0 rect.vert -o rect.vert.spv
glslangValidator -V --target-env vulkan1.0 rect.frag -o rect.frag.spv
python3 embed_spirv.py > shaders.inc
```
Local glslang tool from Debian 13 (15.1.0+1.4.309.0-1), SHA256 archive verified: c3025c4af63244296bc9d466746763c809d3f3f126408fc2c7b07070886a7759, source https://packages.debian.org/trixie/amd64/glslang-tools/download. No packages installed globally.

## Test scope and safety
See ../visual/README.md for CPU-only ICD setup and owner-authorized hardware workflow; same CLI in this version. Hardware testing is one named case per invocation, never unattended, monitor HWR before and after each, stop at first failure. Do not remove dummy primitive or disable hardware recovery. Do not claim that a CPU reference pass demonstrates GE8320 results. Start with legacy empty-full, then no-draw offset, culled/clipped, tiny depth before more complex stress. The exact same case and software build options need to run on variants A/B/C (see ../tiles/AUDIT.md).

Still not covered: combined packed depth/stencil, multi-render-target combinations and actual GPU firmware partial renders. Test output logs contain the observable results for this version.

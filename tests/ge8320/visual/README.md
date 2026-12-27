# Standalone tile readback regression (not a GE8320 emulator)

This is a small Vulkan 1.3 application to test the **defined color output** of LOAD/STORE rendering. It uploads a deterministic nonuniform RGBA8 image, performs an empty pass or exact magenta rectangular clear, then reads every pixel back into a separate buffer. That buffer is initialized to the inverse of the expected result to ensure missing readback cannot falsely pass. 13 named cases cover full and offset renderArea, 1/15/16/17/31/32/33-pixel edges, and the tablet's 800×1340 extent. Both classic renderpasses and dynamic rendering are exercised.

## What was verified
- Built with C11, strict compiler warnings and UBSan against the pinned fork's Vulkan headers.
- Debian 13 Mesa 25.0.7-2+deb13u1 Lavapipe CPU ICD, verified archive SHA256 cf. source below, isolated by manifest: 26/26 cases, zero differing pixels.
- Repeated with Khronos validation layer 1.4.309.0-1 loaded by the Vulkan loader; no validation error, VUID or synchronization-hazard message in captured output. The environment requested synchronization validation; activation wasn't independently confirmed beyond layer loading.
- Negative control omitted the entire image-to-buffer copy: first empty case reported all 4096 pixels different and exited 1. Missing ICD manifest refuses execution with exit 2.
- Tested on CPU software Vulkan, **not GE8320, its proprietary firmware, Vulkan on the tablet, Zink or graphics performance**. vkCmdClearAttachments is not a general 3D draw. No depth, stencil, MRT, actual geometry culling, or stress/partial-render-recovery cases in this first version.

## Build
From a development machine with Vulkan headers and loader:
```sh
cc -std=c11 -O2 -Wall -Wextra -Werror tile_readback.c -lvulkan -o tile_readback
./tile_readback     # dry list; no Vulkan calls
```
In this lab the equivalent uses the pinned checkout's include directory, `-l:libvulkan.so.1` and UBSan.

## Owner-operated run after explicit device-test approval
Do not execute on hardware automatically. Use a tested ICD, a recoverable setup and a read-only HWR counter snapshot before and after **each** case. Stop at any mismatch, timeout, HWR, or unexpected device. Do not flash, tune clocks, force-reset, or disable recovery. Compare the same exact cases for variants A/B/C from AUDIT.md. Confirm the actual device name (must match supplied prefix) and manifest hash before proceeding.
```sh
# Example shape only; substitute verified path and device name.
env -u VK_ICD_FILENAMES -u VK_ADD_DRIVER_FILES \
  VK_DRIVER_FILES=/absolute/path/to/verified-icd.json \
  timeout 20 ./tile_readback --confirm-tested-icd POWER_VR_PREFIX legacy empty-full
```
One hardware case per process; no automated retries. Program waits up to 5s on the fence and aborts on error, but host process timeout is still recommended. Vulkan 1.3, graphics queue, RGBA8 optimal format, host-visible/coherent upload/readback memory and a single isolated device are required. An unsupported memory configuration is a test setup limitation, not evidence of a rendering bug. Dynamic case selection requires dynamicRendering support. Read the HWR count externally. This is a validation harness, not a benchmark.

## Reproduce CPU test
Use a trusted locally available CPU-only Vulkan ICD, set a single manifest in VK_DRIVER_FILES, then invoke `./tile_readback --software`. This mode refuses any non-CPU physical device. In this lab packages were extracted locally, not installed:
- https://packages.debian.org/trixie/amd64/mesa-vulkan-drivers/download ; SHA256 caf2f7d296b7522efe74e40a74bce762a3ce84c33b53b5e54e1248ac2e0a13a5
- https://packages.debian.org/trixie/amd64/vulkan-validationlayers/download ; SHA256 ff7e18ef011ff448ac799daf16134a676ccf9c5987e1a9f4b779611ed5fc3b0d

Output logs: results-dry.txt, results-lavapipe.txt, results-validation.txt, results-negative.txt.

# Linux on the Samsung Galaxy Tab A7 Lite Wi-Fi (SM-T220)

Kernel patches and small userspace pieces that take postmarketOS / Nura + Phosh on the
SM-T220 (`gta7litewifi`, MediaTek MT8768/MT6765) from "boots" to "usable".
Everything was developed and tested on **one** tablet (firmware `T220XXSAEYE4`). It may break yours.

> [!WARNING]
> Needs an unlocked bootloader. Back up your partitions (above all `efs`, `nvdata`, `nvram`, `persist`) first.
> AI-assisted work: the diagnosis and most of the code were written with an AI assistant and checked on real hardware.
> It is **not** submitted to postmarketOS, Mesa or Linux.

## Status

| Hardware | State | Notes |
|---|---|---|
| Display | ✅ | Own KMS driver, scans out DRM buffers directly through the M4U |
| Touchscreen | ✅ | Fixes a firmware race that randomly left it dead at boot |
| Wi-Fi 2.4/5 GHz | ✅ | LineageOS driver built as modules + `t220-wmt` |
| Bluetooth | ✅ detects devices | `t220-bt` bridges `/dev/stpbt` to `/dev/vhci`; pairing barely tested |
| Speakers | ✅ | PulseAudio on `hw:0,0` only, with a small LADSPA equaliser/limiter (`t220_dsp`) |
| Backlight, battery, USB network | ✅ | USB gadget must use ECM unless the `u_ether` fix is applied |
| Accelerometer (auto-rotation), compass | ✅ | Behind the SCP coprocessor, which LK does not start when booting from recovery; the kernel now loads it (patch 0004) |
| Light sensor | 🚧 | Initialises, but delivers no events yet |
| Flatpak | ✅ | Needs patch 0005 and bubblewrap 0.11 |
| GPU (PowerVR GE8320) | 🚧 | Own open-source Vulkan driver (`img-pvr`) draws real triangles and runs zink/GTK4-Vulkan; system still defaults to CPU behind a fuse (`/var/lib/t220-gpu/modo`), see `userspace/gpu/` |
| Cameras, GPS | ❌ | The camera kernel drivers are there, but there is no V4L2 interface: image processing lives in MediaTek's closed Android HAL |
| Microphone | ✅ | `hw:0,1`, left channel (right channel arrives ~8 dB lower); `t220-mic` + PulseAudio source in `t220.pa` |
| Headphone jack | untested | |

## What was wrong (the useful part)

- **Dead touchscreen on some boots.** The Himax driver queues its firmware load 200 ms after probe, but only picks the file name *after* probe finishes. On a slow boot it requested `""` and stayed deaf (0 interrupts).
- **USB NCM receives but never transmits.** The downstream `eth_start_xmit()` rejects `skb == NULL`, which is how NCM's timer flushes a partial NTB.
- **Bluetooth oopses the kernel.** Samsung commented out the bodies of `hci_sock_create()` / `hci_sock_release()`, so BlueZ gets a socket without `sk`. The patch restores the 4.19.191 file.
- **Audio noise and repeats when seeking.** The MTK PCM driver ignores the `pos` ALSA passes to `copy_user` and keeps its own write index, so every rewind desynchronises it.
- **Distorted music.** On `hw:0,0` the same driver also rounds every write down to 16 bytes and reports success, dropping up to 3 frames whenever the write is not a multiple of 4 frames. 48 kHz audio is clean, anything resampled from 44.1 kHz gets a phase jump every few tens of ms (426 in 8 s; 0 with patch 0003).
- **Kernel panic when PulseAudio runs.** The PCM buffer is SRAM without `struct page`; mmapping it corrupts page 0's refcount. MMAP is removed from the PCM flags.
- **On-screen keyboard never shows.** The panel was exposed as DPI, which Phosh treats as an external monitor, so with any pointer device it entered docked mode. It is now DSI, with a physical size.
- **Every frame was copied by the CPU.** Buffers are now mapped in the display IOMMU and read directly as BGRX: 19.8 ms → 0.5 ms of driver CPU time per frame.
- **Sensors dead because the SCP never starts.** LK only loads the SCP firmware on a normal Android boot. `scp_fwload.c` powers its SRAM and loads the image from `/lib/firmware`. Two things matter: the third section of the image (`tinysys-scp-CM4_A_dram`) must sit at buffer offset 0x80000, or the first overlay living there faults; and `ap_dram_size` must stay `0xffffffff` ("no L1C"), because the real section size hangs the coprocessor.
- **Screen flips back and forth near 45°.** `iio-sensor-proxy`'s thresholds have no hysteresis in that plane. `t220-sensorproxy` needs 15° past the diagonal, held for half a second.
- **Flatpak cannot install or run anything.** Four separate causes: no `/var/tmp`; `statx()` without `STATX_MNT_ID`; no `faccessat2()`, so GLib believes existing files are missing on musl; and Samsung's `proc_mount()` using `sget()`, which returns `EBUSY` in an unprivileged PID namespace. bubblewrap 0.13 also needs `openat2()`, so 0.11 is used through `FLATPAK_BWRAP`.
- **On-screen keyboard missing in Qt apps (Telegram).** gnome-session exports `QT_IM_MODULE=ibus` when it is unset, and there is no ibus.
- **Two extra minutes at boot while charging.** `udevadm settle` never drains because the charger keeps sending uevents. Use `--timeout=5` in the initramfs.
- **Slow landscape mode.** pixman has no fast path for OVER + 90°. `pixgiro.c` (LD_PRELOAD for phoc) rotates in blocks with NEON and composes on 4 threads: 37 ms → about 7 ms per full-screen layer, bit-identical output.

## Kernel

Base: [`lowendlibre/kernel_samsung_gta7litewifi`](https://codeberg.org/lowendlibre/kernel_samsung_gta7litewifi) at `d7b62c296e4b021c1d3d278034038518a5d88d8c`. Built with LLVM 11.1.

1. Apply `kernel/0001-sm-t220-linux.patch` with `patch -p1`.
2. For Wi-Fi/Bluetooth, copy `bt/`, `wlan/`, `connfem/` and the missing parts of `common/` from `drivers/misc/mediatek/connectivity/` of
   [`gta7lite/android_kernel_samsung_mt6765`](https://github.com/gta7lite/android_kernel_samsung_mt6765) (`lineage-22.2`, `90c3c5636a71`).
   Keep the existing `*_build_in_adapter.*` files, then apply `kernel/0002-connectivity-as-modules.patch` with `-p1` inside that directory.
3. Build `Image.gz modules dtbs` with `kernel/config`.

Then apply `0003-audio-exact-copy.patch`, `0004-scp-sensors.patch` and `0005-flatpak-syscalls.patch`, in that order, with `-p1`.

Patch 0001 also contains the compiler fixes from the postmarketOS package.
Firmware is **not** included; take it from your own device (`/vendor/firmware`, and the `scp1` partition for the sensors: see `userspace/sensors/scp-extraer-firmware.sh`).

## Userspace

| Directory | Contents |
|---|---|
| `wifi-bt/` | `t220-wmt` replaces Android's `wmt_loader` + `wmt_launcher`; `t220-bt` is the HCI bridge |
| `audio/` | PulseAudio sink **and source** (`t220.pa`), speaker route, real-time priority for the audio threads, `t220_dsp.c` (LADSPA), `t220-mic` (codec registers for the microphone), `t220-pulse` (re-launches PulseAudio cleanly on login) |
| `sensors/` | `t220-sensorproxy` (`net.hadess.SensorProxy` over the MTK sensor nodes, with compass calibration) and a GTK 4 compass app |
| `flatpak/` | LD_PRELOAD shim that shrinks the initial window of GTK 3 apps that ask for 1280x800 |
| `display/` | `pixgiro.c` and its bit-exactness test |
| `keyboard/` | Stevia layouts with a number row, loaded through `G_RESOURCE_OVERLAYS` |
| `packages/` | apk `commit_hooks.d` script that puts locally modified package files back after an upgrade (copies live in `/usr/local/share/t220-ajustes`) |
| `session/` | greetd proxy for phrog's double login, floating windows with the OSK enabled, `pidfd` fallback for GLib on 4.19 |
| `usb/` | Switches the gadget from NCM to ECM |
| `gpu/` | `phoc` wrapper (CPU/GPU/GPU-trial fuse in `/var/lib/t220-gpu/modo`, self-reverts to CPU if the desktop doesn't survive 35 s), `guard.sh` + `t220-gpu-guard.initd` (external watchdog, screenshot-based, runs once per boot), `kmod-gpu-busy/` (out-of-tree module exposing real GPU usage for Resources), `instalar.sh` (not run yet — see PLAN) |
| `sonido-encendido/` | One-shot power-on chime, played straight to ALSA before PulseAudio starts, silent 00:00-07:00 |

Scripts are written for OpenRC and comments are in Spanish.

## Licences

- `kernel/`: GPL-2.0, like the kernel. Vendor files keep their own headers.
- `userspace/keyboard/stevia-layouts/`: derived from [Stevia](https://gitlab.gnome.org/World/Phosh/stevia), GPL-3.0-or-later.
- `userspace/sensors/t220-sensorproxy.c`, `userspace/sensors/t220-brujula`, `userspace/audio/t220_dsp.c`: GPL-2.0-or-later.
- Everything else: MIT, see `LICENSE`.

---

**Resumen en español:** parches y programas para usar Linux en la Galaxy Tab A7 Lite Wi-Fi. Funcionan pantalla, táctil, WiFi, Bluetooth, parlantes, micrófono, rotación automática, brújula y Flatpak. GPU en obras (dibuja de verdad, pero el sistema sigue por CPU por defecto detrás de un fusible). Faltan sensor de luz, cámaras y GPS. Probado en una sola tablet; respalda la tuya antes de intentar nada.

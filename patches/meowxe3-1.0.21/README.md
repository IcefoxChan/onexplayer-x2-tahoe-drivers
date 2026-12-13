# MeowXE3 1.0.21 (live on the X2, 2026-12-13)

What is installed and loaded on the ONEXPLAYER X2 (macOS 26.7.3 Tahoe 25G342) on top of [../meowxe3-1.0.18/](../meowxe3-1.0.18/README.md).

| Component | Loaded version | UUID / SHA-256 |
|---|---|---|
| `MeowXE3.kext` (NMXGPU, /Library/Extensions, AuxKC) | **1.0.21** | UUID 3CB31D5C-DC94-3BB9-AB05-AADFEA26BA84, sha256 f45e64b6...10dcb4 |
| `MeowXE3Accel.kext` | 1.0.18 | sha256 1dc25acd...01d923 |
| `MeowXE3AGDC.kext` | 1.0.15 | sha256 c797de4b...fad799 |
| `MeowXE3Boot.kext` (OpenCore) | 1.0.1 | UUID 65C5765D-B294-3BFE-80B2-85744812BDC6 (suppresses the ghost IONDRV `.Display_boot` so NMXIntelGPUFB is the only display) |
| `NVMTLDriver.bundle` (/Library/GPUBundles) | 1.0.19-joj40-42 + JOJ-44 | NVMTLDriver sha256 568563d2...ef964 |
| `libintelxeav1dec.dylib` (/Library/GPUBundles/nvmtl) | JOJ-44 device linger | sha256 6e3a127a...b3ffd |

Full hashes are in [SHA256SUMS](SHA256SUMS). Binaries are not committed (MeowXE3.kext is about 15 MB); rebuild from the patches.

## Kernel (NMXGPU, `gpu-port/xkpi`) after 1.0.18

| Version | Patch | What |
|---|---|---|
| 1.0.19 | `kernel/1.0.19-postboot-fix.diff` | 0121b GOP logo: read the GOP framebuffer's stolen offset from its own GGTT PTEs (PTL GOP maps at GGTT 0xff000000; stolen = PTE address - 8 MiB), plus the 0124 programmed-mode fixes in `nmx_fb.cpp` |
| 1.0.20 | `kernel/1.0.20-joj38-hidpi.diff` | 0125 HiDPI: panel physical size from the EDID reported as imageWidth/imageHeight, Retina flags on the native mode (NVRAM `meowxe3-no-retina=1` turns it off) |
| 1.0.20 | `kernel/1.0.20-joj43-wake.diff` | JOJ-43 display sleep/wake: WillPowerOff / DidPowerOn delivered strictly alternating, as IONDRVFramebuffer does, so the accelerator display pipe is never left disabled (fixes "Invalid display", display-not-ready watchdog, endless login spinner after display sleep) |
| 1.0.20 | `kernel/build-1020.sh` | offline build script (1.0.19 tree + the two patches above; same pipeline as 1.0.18) |
| 1.0.21 | `kernel/1.0.21-joj38-retina-only-modes.diff` (`patch-1021.py`) | Retina-only programmed modes: 1x scale-resolutions under 4/5 of the native raster are refused, so CoreDisplay lists the 2x modes (1024x640 .. 1920x1200 HiDPI) in the default list. NVRAM `meowxe3-hidpi-1x=1` restores the 1x modes |

Login window: `/Library/Preferences/com.apple.windowserver.plist` `DisplayAnyUserSets` is set to 1280x800 @ 2x so loginwindow
lays out for the size WindowServer starts with (otherwise it filled only part of the screen after WindowServer switched to the saved
1920x1200 @ 2x set about 12 s later). The user desktop stays 1920x1200 @ 2x. Changing the resolution in System Settings can rewrite this set.

## Userspace (NVMTLDriver plugin, video)

| Patch | What |
|---|---|
| `userspace/joj40-strict-sandbox.diff` | JOJ-40: plugin works under strict app sandboxes (no file writes outside allowed containers; latches cache writes off on deny) |
| `userspace/plugin-anon-shm.diff` + `nvmtl_anon_shm.h` | anonymous shared memory instead of named shm for sandboxed clients |
| `userspace/ui-hitch/0001..0003` (+ `patch_ll.py`, `patch_vk.py`, `README.txt`) | JOJ-41/42: descriptor-pool sizing and background prefetch (System Settings icon / UI hitches), shared read-only spv/air cache, visible-function memo. Build tag 1.0.19-joj40-42-20261213 |
| `userspace/joj44-shorts-video.diff` (`joj44-REPORT.md`) | JOJ-44 YouTube Shorts stutter: zero-copy for 720/540/480-wide portrait planes (row % 32 instead of % 64) and a 5 s Vulkan device linger in libintelxeav1dec (device create/teardown 40-66 ms per session -> kept) |

## Still open

- YouTube Shorts edge blocks / desktop widgets rendered half (suspect: `NVDisplayPipe::iopCopyTail` 270 deg tile copy without a GPU-completion wait).
- Boot "Invalid display" delay of about 12 s; `CGDisplayCopyAllDisplayModes(d, NULL)` still reports few HiDPI modes without `dupLowRes` on some paths.

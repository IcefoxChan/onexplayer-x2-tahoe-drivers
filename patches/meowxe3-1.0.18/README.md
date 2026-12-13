# MeowXE3 1.0.18 unified (2026-12-13)

One package for the ONEXPLAYER X2 (macOS 26 Tahoe, Arc B370 / Xe3): everything of the 1.0.17 unified build
([../meowxe3-unified/](../meowxe3-unified/README.md)) plus four new tracks.

| track | what | default | switch |
|---|---|---|---|
| kernel: MOVNTI fast copy (`kernel/0201`, `0202 nmx_fastcopy.h`) | 270/90/180 deg + HiDPI scan-out copies with 64-bit GPR non-temporal stores (no SSE/AVX state in the kext). X2 bench: 270 deg into WC VRAM 6.9-11.5 ms -> 1.75-2.5 ms per frame | on | `sysctl debug.nmxaccel_fast_copy=0`, boot-arg `meowxe3-fast-copy=0` |
| kernel: GGTT direct scan-out (`kernel/0121-0123`, `0201`) | IOSurface pages -> dma-buf -> xe `ttm_bo_type_sg` -> GGTT scan-out, 6-entry LRU, CLFLUSHOPT, auto fallback to copies on any error or >100 ms commit | off | boot-arg / NVRAM `meowxe3-direct-scanout=1` (extended head, unrotated panel `meowxe3-fb-transform=5`) |
| kernel: 0121 GOP logo preserve (`kernel/0121-preserve-gop-logo.patch`) | keeps the firmware Apple logo through 0115's stolen-FB drop: stash before the drop, restore into scan-out slot 0 in `nmx_fb_open()`, freed on every exit | on | `meowxe3-no-gop-preserve=1` |
| userspace: Intel HW video decode (`video-hwdec/`) | Mesa 26.3.0 ANV with Vulkan Video decode on by default (`0012`), FFmpeg 9.0.2 Vulkan hwaccel, VideoToolbox decoder registered in-process by NVMTLDriver (port of yusufklncc/intel-gpu-macos-driver, MIT). H.264 / HEVC (Main10) / AV1 / VP9 | on | `NVMTL_NO_HWDEC=1`, `/Library/GPUBundles/nvmtl/no-hwdec`, `NVMTL_NO_HWDEC_AVC=1`, `ANV_NO_VIDEO=1` |
| audio: X2 Clean Mic (`mic-denoise/`) | RNNoise v0.2 (48 kHz) real-time denoise: Built-in Input -> `x2-mic-denoise` -> `X2CleanMic.driver` (BlackHole 6008d29, GPL-3, built renamed) -> apps. Offline: noise floor -36 dB | installed separately | `mic-denoise/uninstall.sh` |

Merge: `0121-preserve-gop-logo.patch` applies with `patch -p3` on top of the scanout 1.0.18 tree with 0 rejects / 0 fuzz; the
GGTT direct-flip code and the GOP restore touch different parts of `nmx_fb_bridge.c`. Build: xe 194/194 + runtime 80/80, 0 failures,
0 new warnings, `nm -u` identical (628), `kmutil libraries --undef-symbols` resolves all; MeowXE3/MeowXE3Accel 1.0.18 keep the live
bundle ids, `IOGLBundleName=NVKZinkGLDriver`, `IOGraphicsFamily` + `kpi.iokit`.

Hardware encode is not included: the Mesa build has no Xe2/Xe3 VDEnc encode path yet.

Install (on the X2): `sudo ./install-unified-1.0.18.sh --all --yes --backup DIR` - full backup of `/Library/Extensions/MeowXE3*.kext`,
`/Library/GPUBundles` and the display override, install, `/Library/GPUBundles/nvmtl/fc-prune`, `kmutil install --update-all`; a kmutil
failure restores the backup by itself. The AuxKC is rebuilt through `kmutil load -p` (MeowXE3, MeowXE3Accel, MeowXE3AGDC and the PCIe BT transport from its permanent copy): `kmutil install/create --update-all` stop with "Missing Developer Kit" on 25G342. It runs kmutil load with -z (no approval check), which works because Kext Signing is disabled and Kernel Extension User Consent is DISABLED on the X2 (csrutil / spctl kext-consent); without -z a new ad-hoc build is refused with "not approved to load" until Allow is clicked in System Settings. The installer only reports success once kmutil inspect shows the new UUIDs (kmutil load -z then returns 28 = requires a reboot). Undo: `sudo ./rollback-unified-1.0.18.sh --yes [DIR]`. `package-1.0.18.sh` is the packaging
script used for the kexts. Safari WebGL Option A (CoreTypes `MeowXE3/` copy) stays optional, as in 1.0.17.


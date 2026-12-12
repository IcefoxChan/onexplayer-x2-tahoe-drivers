# MeowXE3 unified build (2026-12-13)

All verified MeowXE3 / X2 graphics tracks from the night of 2026-12-12 to 2026-12-13, merged into one userspace and one kernel build.
They are built and signed on the X2 but **not installed yet**. The device still runs MeowXE3 1.0.15.

| Track | Area | Result (measured on X2) |
|---|---|---|
| JOJ-12 v2 | NVMTLDriver | spvcache/aircache sandbox denial storm gone (about 62k denials in 10 min from iconservicesagent); opt-in function-constant prune: `fixed_frag_lph_cph` first compile 3871/4942/5546 ms -> 90/50/98 ms |
| JOJ-24 | NVMTLDriver | bi-planar video IOSurfaces imported zero-copy: per-frame 720p 3.18 -> 1.14 ms, 1080p 4.52 -> 1.44 ms, 4K 9.89 -> 2.58 ms, 0 wrong texels |
| JOJ-16 | NVMTLDriver | Safari WebGL Option A: plugin root from the loaded image (CoreTypes `MeowXE3` copy that WebKit's GPU process may map), in-process AIR translation, quiet sysctl fallback |
| JOJ-25 | Zink | Phase 2 direct IOSurface blit (`NVKZINK_DIRECT=1`), output identical byte for byte to the default path |
| JOJ-13 / JOJ-14 | NMXAccel / NMXGPU | S4 wake re-enable; external display hot-plug + upright mirror (0118/0069) |
| JOJ-22 | NMXGPU | HiDPI modes exposed (0119): ValidForHiRes flags, scaled aperture, native-size 2x |
| JOJ-26 | NMXAccel | logout/login hang: bounded WSAA drain watchdog (`debug.nmxaccel_logout_watchdog`) |
| JOJ-27 | NMXGPU / NMXAccel | extended desktop: second head `NMXIntelExtGPUFB` (0120/0070), `meowxe3-ext-head=0` falls back to the mirror |

Build verification: NVMTLDriver 333 = 333 warnings (0 new). NMXGPU: 0 compile failures, nmx_fb_bridge.c 294 = 294 and nmx_fb.cpp 0 = 0 warnings. NMXAccel: 26 = 26 warnings (0 new). All bundles pass `codesign --verify --strict`. Kexts are at 1.0.17.

## Layout
- `individual/` - each track's patch as delivered (U* = userspace nvmd tree, K* = kernel tree, Z1 = Mesa/Zink)
- `series-userspace/`, `series-kernel/` - `git format-patch` of the unified trees, in order, including the merge fixes
- `unified/` - one diff each: `meowxe3-unified-userspace.diff` (on b7dbcf5), `meowxe3-unified-kernel.diff` (on 5939904); see `BASES.txt`
- `display/DisplayProductID-a23` - the 16:10 override for HSX0A23 with the two portrait 1600x2560 entries removed. HiDPI: 1280x800, 1440x900, 1680x1050, 1920x1200, 1152x720, 1024x640. Native/scaled: 2560x1600, 1920x1200, 1680x1050, 1440x900, 1280x800. `.minimal` is the same without the 1152x720 and 1024x640 tiers
- `install-unified.sh` / `rollback-unified.sh` - the scripts that ship in the device archive. Without options plus `--yes` they only check and print a plan. They back up the live files first

## Merge fixes
- `NVMTLLibraryLoad.m` aircache probe: the JOJ-12 v2 no-report `sandbox_check` and the JOJ-16 "sandboxed: no probes" guard are combined (`denied = sandboxed || nvmtl_sandbox_denies(...)`)
- the fc-prune flag file resolves through `NVMTL_GPU_PATH`, so the relocated CoreTypes copy honours it too
- `nvrm-accel.cpp`: JOJ-26 moved the `performTransaction` body into a static helper. Inside it, 0070's head-1 bypass now uses `self`. The file equals a clean 3-way merge of both tracks
- Info.plists are at 1.0.17 (CI used 1.0.16 already). The NMXAccel personality names `IOGLBundleName = NVKZinkGLDriver` like the live MeowXE3Accel

## Install (when ready, on the X2)
The device archive is at `/Volumes/UNPLUGGED/ONEXPLAYER-X2-Hackintosh/staging-step2/unified-20261213/` and holds signed bundles, tarballs, SHA256SUMS and MANIFEST.md.
```
sudo ./install-unified.sh --check            # integrity + signatures + plan only
sudo ./install-unified.sh --userspace --yes  # then log out/in
sudo ./install-unified.sh --all --yes        # + display override + kernel (kmutil), then reboot
sudo ./rollback-unified.sh --yes             # undo from the automatic backup
```
Kill switches: `/var/db/nvmtl-no-host-planes` (video planes), boot-arg `meowxe3-ext-head=0` (extended desktop), `sysctl debug.nmxaccel_logout_watchdog=0`, remove `/Library/GPUBundles/nvmtl/fc-prune`.

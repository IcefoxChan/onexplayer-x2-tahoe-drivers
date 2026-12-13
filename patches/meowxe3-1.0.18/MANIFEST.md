# MeowXE3 1.0.18 unified build 2026-12-13 (ONEXPLAYER X2, macOS 26.7.3 Tahoe, Arc B370 / Xe3)

Built on X2 in /private/tmp/meow-build-unified-1.0.18 (APFS clone of the scanout-zerocopy 1.0.18 kernel-work, paths rewritten).

## kernel-bundles.tgz - MeowXE3.kext + MeowXE3Accel.kext 1.0.18 (+ NMXGPU/NMXAccel com.nullmoth twins)
- base: scanout-zerocopy-20261213 1.0.18 = unified 1.0.17 (S4 wake, ext display hot-plug + mirror 0118/0069, HiDPI 0119,
  logout watchdog, extended head 0120/0070) + MOVNTI fast transpose (nmx_fastcopy.h, debug.nmxaccel_fast_copy=1 default)
  + GGTT direct scan-out (opt-in meowxe3-direct-scanout=1)
- merged: 0121-preserve-gop-logo.patch (fork_xe.py, override/src/nmx_fb_bridge.c, xnu/nmx_kext.cpp) applied with
  patch -p3, 0 rejects / 0 fuzz. nmx_fb_open() -> nmx_fb_open_locked() + wrapper that always frees the GOP copy;
  slot 0 gets the GOP logo instead of memset 0; the GGTT direct-flip LRU (dent[]) and nmx_fb_direct_flip() are untouched.
  Opt-out: boot-arg / NVRAM meowxe3-no-gop-preserve=1.
- build: build-guest.sh xert: xe 194/194, runtime 80/80, 0 failures. Warnings vs scanout 1.0.18: xe 64769 = 64769,
  runtime 9372 = 9372, nmx_fb_bridge.c 294 = 294, xe_plane_initial 338 = 338, xe_ttm_stolen_mgr 307 = 307, xnu 16 = 16: 0 new.
- NMXGPU 15518576 B (= scanout 15514256 + 4320 B GOP code); nm -u identical (628); kmutil libraries --undef-symbols: all resolved.
- NMXAccel = scanout 1.0.18 binary (unchanged). MeowXE3Accel IOGLBundleName=NVKZinkGLDriver, MetalPluginName ../../../Library/GPUBundles/NVMTLDriver,
  OSBundleLibraries include com.apple.iokit.IOGraphicsFamily + com.apple.kpi.iokit.
- Info.plists = live identities (com.meowxe3.MeowXE3 / com.meowxe3.MeowXE3.Accel), only CFBundleVersion/ShortVersion -> 1.0.18.
- ad-hoc signed; codesign --verify --strict --deep OK, plutil -lint OK; unsigned branded binaries == NMX* binaries.

## userspace-bundles.tgz
- GPUBundles/NVMTLDriver.bundle: 1.0.17 unified plugin (JOJ-12 v2 UI shader fix + fc-prune, JOJ-24 video planes, JOJ-16 Safari WebGL A)
  + Intel HW decode -> VideoToolbox (H.264/HEVC/AV1/VP9) from video-hwdec-20261213. Switches: NVMTL_NO_HWDEC=1, nvmtl/no-hwdec, NVMTL_NO_HWDEC_AVC=1, ANV_NO_VIDEO=1.
- GPUBundles/nvmtl/{libvulkan_intel.dylib (Mesa 26.3.0 -Dvideo-codecs=all), libintelxeav1dec.dylib, libavcodec.63.dylib, libavutil.61.dylib}
- MeowXE3/: Safari Option A relocated tree (CoreTypes.bundle/Contents/Library/MeowXE3); NOT installed by default (sealed system volume).
- libnvk_zink.dylib: Zink Phase 2 (NVKZINK_DIRECT=1 opt-in)
- all: codesign --verify --strict (--deep for bundles) OK
## DisplayProductID-a23 (+ .minimal): cleaned 16:10 HiDPI override. nvmtl-prewarm.sh: shader cache prewarm.
## fc-prune flag: /Library/GPUBundles/nvmtl/fc-prune (NVMTLDriver looks up "nvmtl/fc-prune" under the plugin root)

## install
sudo ./install-unified-1.0.18.sh                # check only
sudo ./install-unified-1.0.18.sh --all --yes --backup DIR   # backup -> kernel + userspace + display + fc-prune -> kmutil install --update-all
A kmutil failure (rc != 0 or any error line) restores the backup automatically. Undo: sudo ./rollback-unified-1.0.18.sh --yes [DIR]
patches/: 0121-preserve-gop-logo.patch + scanout 0121..0202 diffs. logs/: build-xert.log, package log, kmutil undef logs.
Integrity: shasum -a 256 -c SHA256SUMS


# gfx-gpurot: deep fix #1, GPU-rotated scan-out (MeowXE3 1.0.23 + MeowXE3Accel 1.0.19 + NVMTL gfxopt-0010)

**Status (2026-12-14):** built; kmutil resolves both kexts on the X2 (0 missing symbols); **not installed**. NVMTL 0010 is
deployed and does nothing until the kernel publishes `debug.nmxaccel_gpu_rotate_info` with on=1, and the installed Accel 1.0.18
doesn't have that sysctl.

## Problem
The X2 panel is mounted at 270 deg and the desktop is HiDPI (3840x2400 frames on the 2560x1600 timing). The CPU in
MeowXE3Accel resampled and rotated every panel frame (`nmxCopyScaledNT`, ~4.1 ms CPU per frame), plus ~2.4 ms of GPU fence wait.

## Hardware rotation?
**No.** Xe3 planes (display version >= 13) only do ROTATE_0 / ROTATE_180 (Linux `skl_universal_plane.c`). 90/270 needed
Y-tiled, rotated GGTT views, and display 13+ dropped it. So the GPU does the rotation.

## Design
1. **NVMTL (WindowServer only):** at `commit`, if the command buffer writes one of the 4 panel framebuffer surfaces listed in
   `debug.nmxaccel_gpu_rotate_info`, a compute pass (`nvrot.metal`: 32x32 tiles staged in threadgroup memory, bilinear, the
   same pixel-centre maths as the CPU copy) writes the rotated frame into one of four 1600x2560 BGRA IOSurface "companions".
   They form a ring, and the pass never writes the front companion or the last two used. It sets `NMXRotSurf` on the
   frame surface. When the command buffer completes without error, it writes `NMXRotDone = (NMXPublished << 32) | companion`
   just before `NMXPublished`.
2. **MeowXE3Accel:** ordered flips (`debug.nmxfb_blob_ordered=1`) call `nmxGpuRotFlip` before the CPU copy. If the number in
   `NMXRotDone` equals the surface's `NMXPublished`, the companion is flushed out of the LLC (CLFLUSHOPT) and handed to NMXGPU's
   GGTT direct scan-out with `NMX_SCANOUT_PREROTATED`. Otherwise that frame gets the old CPU copy.
3. **MeowXE3 (NMXGPU):** `nmxDirectScanout` accepts a rotated head 0 when the surface is flagged pre-rotated.

## Switches (all off by default)
| Switch | Where | Default |
|---|---|---|
| `meowxe3-direct-scanout=1` | NVRAM or boot-arg, read by NMXGPU at boot | unset (off) |
| `debug.nmxfb_blob_ordered` | sysctl, runtime | 0 |
| `debug.nmxaccel_gpu_rotate` / boot-arg `meowxe3-gpu-rotate=1` | sysctl, runtime | 0 |

## Install (not done yet; needs approval)
```
mkdir stage && tar xzf MeowXE3-1.0.23-gpurot-kexts.tgz -C stage && cp install.sh rollback.sh stage/ && stage/install.sh
sudo nvram meowxe3-direct-scanout=1      # NVRAM only, not OC_EFI
sudo reboot
```
After the reboot nothing changes yet (gpu_rotate=0, ordered=0); the CPU path is the same as today.

## Turn on / test (runtime)
```
sudo sysctl debug.nmxfb_blob_ordered=1 debug.nmxaccel_gpu_rotate=1
sysctl debug.nmxaccel_gpu_rotate_info          # v1 1 <front> 3840 2400 1600 2560 270 <ids>
sysctl debug.nmxaccel_gpu_rotate_flips debug.nmxaccel_gpu_rotate_nocomp debug.nmxaccel_gpu_rotate_stale \
       debug.nmxaccel_gpu_rotate_refused debug.nmxaccel_direct_flush_us
```
flips should go up about 1 per frame, with stale/nocomp only around mode changes. Check visually with scrolling, window drags
and Shorts. After the reboot, WindowServer loads NVMTL 0010.

## Runtime fallback
- Any miss (no companion, stale frame, NMXGPU refuses) means that frame is CPU-copied as before.
- NMXGPU turns direct scan-out off for good after a failed or >100 ms commit, and copies resume.
- `sudo sysctl debug.nmxaccel_gpu_rotate=0`: the next frame is copied again, and NVMTL stops encoding the pass.
- Full revert: `rollback.sh <backup dir>` + reboot, and `sudo nvram -d meowxe3-direct-scanout`.

## Expected savings (per 120 Hz frame)
- CPU: the 4.1 ms copy/rotate goes away. The CLFLUSHOPT of the 16 MB companion replaces it (estimate ~0.5-1.5 ms,
  measured by `debug.nmxaccel_direct_flush_us`). Phase 2 maps the companions uncached/WC on the GPU, which removes the flush.
- Fence wait (~2.4 ms): most of it goes, because the flip only waits for the command buffer that already ends with the rotate.
- GPU: +0.5-1 ms (measured with `tests/gpt.m`). Max channel diff vs the CPU reference is 2/255, with 0 pixels > 3.

## Risks
- This is the first use of GGTT direct scan-out on the rotated internal panel. A wrong pitch or tiling shows garbage until
  gpu_rotate=0. Frames are flipped only when NMXGPU accepts them, and a >100 ms commit turns it off automatically.
- `meowxe3-direct-scanout=1` also turns on direct flips on unrotated (external) heads.
- 4 x 16 MB companions = 64 MB more GPU memory in WindowServer (only while on).
- Coherency relies on the flush. A missed flush shows up as stale tiles (the same failure mode as today's suspected Shorts bug).
- With the new Accel loaded, NVMTL 0010 reads one sysctl per WindowServer commit (microseconds).

## Files
- `kernel/gpurot-accel.diff` (nvrm-accel.cpp, MeowXE3Accel 1.0.18 -> 1.0.19), `kernel/gpurot-nmx_fb.diff` (NMXGPU on 1.0.21),
  `kernel/build-accel.sh`, `kernel/build-meowxe3.sh`
- `userspace/gfxopt-0010-gpurot.diff` (on top of 0009b), `userspace/nvrot.metal` (embedded as nvrot_lib.h by tests/mklib.m)
- `tests/gpt.m`, `install.sh`, `rollback.sh`, `SHA256SUMS`

# NVMTL gfx-opt 0018: cpuopt (WindowServer per-frame CPU trims)

Base: 0016 + venc (hwenc registration kept) + 0017 (render twin, off by default) = X2 ~/sbtest/rttwin/plugin (rebuild of it is byte-identical in size to the live 0017 v3).

## Profile (sample 208 6 s, idle login screen, ~47-57 fps, WS 35-48% CPU, 7.0-8.3 ms CPU/frame)
On-CPU samples 1424 (1.8 ms interval). By library: QuartzCore 252, libvulkan_intel 171, objc 161, kernel 157, SkyLight 116, malloc 114, CF 105, NVMTL self 72.
Time under NVMTL entry points (inclusive, on-CPU): pump worker (nvmtlAdvancePart / gsub feed) 205, drawIndexedPrimitives 129, commitAndWaitUntilSubmitted 113, setRenderPipelineState 64, setFragmentSamplerState 33, renderCommandEncoderWithDescriptor 21, commandBuffer 20, drawPrimitives 20.
=> NVMTL is ~47% of WS CPU (~3.5-4 ms/frame); CoreAnimation/SkyLight/objc in WS itself are the other half, so 1-2 ms/frame total is not reachable from NVMTL alone.
Specific waste found:
- sysctl debug.nmxfb_blob_ordered read up to 3x per commit (39 samples, ~3%) -> cached 100 ms (this patch).
- surface-writer map keys built with stringWithFormat per surface per part -> NSNumber (this patch).
- pump worker 1 ms fence-poll slices: each slice = syncobj wait ioctl + device-status ioctl + libdrm fstat (fstat alone 67 samples ~5%). Not changed: the existing wake-up mode (NVMTL_GSUB_WAKE=1) was measured earlier at +0.3 ms on the committing thread; a longer slice delays ahead submission. Candidate: drop the per-ioctl fstat in libdrm drmNmxIoctl, or skip anv device-status check on timeout.
- per-draw: objc retain/release, descriptor snapshot (already reuse/dirty-only), anv dynamic state copy. Spread thin; needs a draw-path rewrite (batch state, avoid per-draw ObjC).

## Switch
touch /var/db/nvmtl-cpuopt-off (or NVMTL_CPUOPT=0), restart WindowServer.

## Result
A/B with the same binary, fresh WS each, login screen, meas.sh 20 s: off 7.44 / 8.12 ms/frame; on 8.26 / 7.04 / 7.09 ms/frame. Gain is within noise (~0.2 ms expected). Output identical (pure caching).


## 0019 (on top of 0018): file switch /var/db/nvmtl-gsub-wake for the existing blocking GPU wait (gfx-opt 0003 wake-up mode)
The pump worker otherwise polls fences in 1 ms slices (syncobj wait + device-status ioctl + libdrm fstat each).
A/B at the login screen (fresh WS each, meas.sh 20 s): poll 83 fps, 34-40% CPU, 4.2-4.7 ms/frame; wake 73-81 fps, 25-30% CPU, 3.0-4.0 ms/frame.
Earlier worker saw +0.3 ms p50 commit CPU on the committing thread with wake; net WS CPU is still ~10 points lower here. fps 73-81 vs 83 needs a recheck.
Kernel-side finding for damage work: gpurot flip flushes the whole 1600x2560 companion (16 MB clflush) on a kernel thread call, ~1.2 ms CPU per frame (debug.nmxaccel_gpu_rotate_flush_us), plus the full-frame nvrot compute pass on the GPU.

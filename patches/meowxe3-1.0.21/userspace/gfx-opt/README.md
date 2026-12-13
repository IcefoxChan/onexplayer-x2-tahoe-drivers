# gfx-opt 2026-12-13: WindowServer / desktop stutter profiling (X2, MeowXE3 1.0.21 + NVMTLDriver JOJ-40..44)

Status: **staged, NOT installed** (WindowServer maps NVMTLDriver at login, so the change only takes effect after a logout or a reboot; neither was done).

## Measurements (live stack, X2, 2560x1600 panel @ 120 Hz)

CAMetalLayer present microbenchmark (`bench present`, 2000x1400 drawable, 4 blended quads/frame, 8-12 s):

| Case | presented-interval p50 / p95 / p99 | intervals > 25 ms | effective fps (target 120) |
|---|---|---|---|
| still window | 9.8 / 19.2 / 25.7 ms | 1.15 % | 87.4 |
| window moving each frame | 10.3-10.4 / 20.2-20.4 / 23.1-23.6 ms | 0.55-0.69 % | 91.0-91.5 |

WindowServer `sample` (5 s, during the moving-window run): ps showed WindowServer at 107.8 % CPU while compositing. Main thread is about 43 % busy (1331/3085 samples in update_display_callback, 626 in CompositorMetal::CompositeLayersToDestination).
- **Main-thread lock waits: 212 samples (6.9 %), all on `objc_sync_enter([NVMTLCommandBuffer class])`.** About 131 of them come from
  renderCommandEncoderWithDescriptor / setFragmentTexture -> `nvmtl_surface_in_for_cb` -> `nvmtl_surface_pending_write`. The rest come from enqueue, dealloc and commit.
  While the lock is held, the G-SUB worker runs `nvmtl_gsub_ahead_pass` -> `nvmtlSubmitAhead` -> `vkQueueSubmit` -> `xe_exec_ioctl` (a kernel round trip).
- **G-SUB workers busy-poll**: `nvmtl_gsub_wait_feeding` uses 1 ms slices (NVMTL_SUBMIT_POLL_US). Each slice is a vkWaitForFences call, which makes a drmSyncobjWait ioctl plus an `anv_xe_get_device_status` ioctl.
  `drmNmxIoctl` calls **fstat() on every ioctl**: 176 self samples on one worker, about 25 % of its time in the wait path.
- GPU clock is not the limit: MeowXE3GPUFreq ramps from RC6 to 1500-1633 MHz under load (RP0 2200, RPe 850-900, RPn 100).

Offscreen Metal (`bench off`): empty commit+wait p50 0.02 ms / p99 0.48 ms. A new shader with newLibraryWithSource takes 190-500 ms cold and 0.5 ms once cached. newRenderPipeline takes 8-415 ms cold and 2 ms cached.
A 2560x1600 IOSurface takes 6.1 ms p50 / 24 ms p95 to create and wrap as a texture, and 3.5 ms to render one quad into it (8 blended quads into a private texture take 4.1 ms). replaceRegion of 16 MB runs at about 7 GB/s.

## Change (staged)

`gfxopt-0001-split-surface-writer-lock.diff` (NVMTLEventSync.m) gives the pending-IOSurface-write map its own lock instead of the global class lock.
WindowServer's encoder creation no longer waits behind a vkQueueSubmit on the G-SUB worker. The lock order is always class lock -> map lock.
`NVMTL_WRITERS_LOCK=class` restores the old behaviour without a rebuild. The build uses the same flags as build44.sh and the same undefined-symbol set. The base rebuild has the same UUID as live (AE771576).
Verified only in app processes via libredir MTL_PLUGIN_OVERRIDE (offscreen, 2-thread IOSurface encode, and a GUI CAMetalLayer present): no crash, and the log shows "surface-writer map lock split".
**Not yet verified inside WindowServer.** Its effect on desktop frame pacing still needs a before/after run after a logout.

- Live backup: ~/meowxe3-backups/gfx-opt-20261213/live/ (NVMTLDriver sha256 568563d2..., CodeResources)
- Staged build: ~/meowxe3-backups/gfx-opt-20261213/staged/NVMTLDriver (sha256 ea9d5e70...)
- Install: `~/sbtest/deploy42.sh ~/meowxe3-backups/gfx-opt-20261213/staged/NVMTLDriver`, then log out and back in
- Roll back: `~/sbtest/deploy42.sh ~/meowxe3-backups/gfx-opt-20261213/live/NVMTLDriver`

## Next (larger)
1. Release the class lock around vkQueueSubmit in nvmtl_gsub_ahead_pass. This is the other ~80 samples of main-thread waits.
2. libdrm `drmNmxIoctl`: cache the fd type instead of calling fstat per ioctl. Replace sliced fence polling with a blocking wait plus an eventfd/kqueue wake.
3. Large IOSurface create+wrap cost (6-24 ms) and linear IOSurface render targets.


---

## Update 2026-12-13 ~09:55 PST: combined build (0001 + 0002 + 0003)

Staged: `~/meowxe3-backups/gfx-opt-20261213/staged/NVMTLDriver` (sha256 3b73383a..., UUID 119B09C4). The earlier 0001-only build is kept as `staged/NVMTLDriver.0001-only`. Live backup: `live/` (568563d2..., unchanged).
Diff against the build44 tree (= live UUID AE771576): `gfxopt-combined-0001-0003.diff` (NVMTLEventSync.m only; same 333 warnings as base; built with build44.sh flags).

| # | Change | Default | Env switch |
|---|---|---|---|
| 0001 | Pending-IOSurface-write map gets its own lock instead of the class lock | ON | NVMTL_WRITERS_LOCK=class |
| 0002 | Ahead-pass vkQueueSubmit runs **outside** `@synchronized([NVMTLCommandBuffer class])`. Parts are prepared under the lock, then submitted in order by the same serial execution worker after the lock is released. The queue stays serialized by nvmtl_submit_mutex, as on the worker's existing direct-submit path. On a failed submit the part is marked aheadFailed and later parts of that cb are not submitted | ON | NVMTL_GSUB_DEFER=0 |
| 0003 | Worker GPU wait: one helper thread blocks on the fence and the worker sleeps on a semaphore woken by GPU-done or a new commit, replacing 1 ms poll slices | **OFF** | NVMTL_GSUB_WAKE=1 |

0003 is off because it measured worse: waking the worker on every commit raised encode+commit CPU on the committing thread from p50 0.13-0.14 ms to 0.43-0.57 ms (2-thread IOSurface bench), although its max dropped from 35 ms to 17 ms. For WindowServer's main thread that trade is wrong, so 1 ms slicing stays.
libdrm `drmNmxIoctl` fstat-per-ioctl: the live libdrm.2.dylib source was not found on X2, N5 or the build host. The only related source is the upstream reference `~/x2-video-hwdec/ref-yusuf/user/xemac/xemac.c` (fd check with fstat at line 738). Not patched; the binary needs its source.

### Isolated tests (libredir MTL_PLUGIN_OVERRIDE, same process type; live/base vs combined)
- 2-thread IOSurface encode/commit (2560x1600 + 1000x700 targets, 3 in flight, 6 s and 20 s stress). Base p50 0.13-0.14 ms, p99 0.27-0.76 ms. Combined (wake off) p50 0.135-0.138 ms, p99 0.30-0.75 ms. 178-182 fps both; the bench is GPU-bound. 0 crashes and 0 G-SUB BUG / submit FAILED lines. The log confirms "ahead submits OUTSIDE the class lock" and "surface-writer map lock split".
- Offscreen: empty commit+wait p50 0.137 -> 0.059 ms (p99 0.53 -> 0.25). Cold shader newLibraryWithSource p50 112 / 70 ms (noise; the translator is unchanged). Warm 0.49 / 0.44 ms. 8x full-screen blend 3.90 / 3.97 ms. 2560x1600 IOSurface create+wrap p50 6.6 / 9.1 ms, p95 23.9 / 13.2 ms.
- On-screen present could not be re-measured: the X2 display was asleep (IODisplayWrangler power state 2), so presentedTime returned 0 frames for both builds.
- None of these isolated benches reproduces WindowServer's lock contention. The real gain needs a WindowServer run after logout.

### Root causes for the two symptoms
1. **Browser scroll looks like a full repaint/stutter.** Every new texture or IOSurface costs a kernel BO allocation:
   `newTextureWithDescriptor` -> `anv_AllocateMemory` -> `anv_device_alloc_bo` -> `drmNmxIoctl` (xe GEM create in MeowXE3.kext). That is 168 of 173 samples.
   Measured newTexture+release: 512x512 p95 2.6 ms, 3840x256 1.4 ms p50, 1920x1200 3.1 ms, 2560x1600 5.5 ms p50 / 8.8 ms p95. A 2560x1600 IOSurface create+wrap is 6.6 ms p50 / 24 ms p95. Apple GPUs take about 0.05 ms.
   Chrome's compositor allocates raster tiles and IOSurfaces while scrolling, so each burst of new tiles costs whole frames. WindowServer also churns textures: "newTextureWithDescriptor: 3840x256" logged 28672 times and 64x64 logged 24576 times since boot (about 2 h).
2. **System Settings / native apps feel slow.** The same allocation cost hits CoreAnimation backdrop/vibrancy textures (the 3840x256 strips). On top of that come cold shader translation (70-610 ms per new library, 7-415 ms per new pipeline) the first time a view or effect appears, and the WindowServer lock stalls that 0001/0002 address.

### Next (needs more work or a reboot)
- A size-bucketed VkDeviceMemory/BO recycle cache in NVMTLDriver (reuse after the fence retires) would make repeat texture/IOSurface allocations ~0.05 ms. This is the biggest remaining userspace win, but it touches memory lifetime, so it needs its own careful build.
- MeowXE3.kext GEM create: check for per-allocation page zeroing / wiring / VM bind cost (~3 GB/s now). Needs a kext build + reboot.
- Source for libdrm drmNmxIoctl, to drop fstat per ioctl.

### Activate
`~/sbtest/deploy42.sh ~/meowxe3-backups/gfx-opt-20261213/staged/NVMTLDriver` (atomic rename; the running WindowServer keeps its mapping), then log out and back in. Newly launched apps pick it up immediately.
Roll back: `~/sbtest/deploy42.sh ~/meowxe3-backups/gfx-opt-20261213/live/NVMTLDriver`, then log out.


---

## Update 2026-12-13 ~10:30 PST: 0004 image-memory reuse pool (combined build 0001+0002+0003(off)+0004)

Staged: `staged/NVMTLDriver` (sha256 f850aa3f..., UUID 7DD65854). Previous: `staged/NVMTLDriver.0001-0002` (3b73383a...). Live backup `live/` (568563d2...) untouched.
Patch: `gfxopt-0004-image-memory-pool.diff` (nvmtl_vk.c). Bench: `x2-pool-bench.m` (`pb loops` / `pb big` / `STRESS_S=15 pb stress`).

### Design
- Freed device-local colour/depth/MSAA image memory (`nvmtl_vk_image_destroy`) is parked in a per-process pool instead of `vkFreeMemory`.
- `nvmtl_vk_alloc_image_mem` takes a block with the **same memory type index**, size in [need, need + max(need/8, 64 KB)], and at least the requested alignment. Otherwise it allocates as before.
- **GPU-safety:** every queue submit gets a sequence number under `nvmtl_submit_mutex`. `g_done_seq` is advanced when a fence is seen signalled (finish/poll). A parked block records the last submitted sequence at release, and it is handed out only when `g_done_seq >= that`. The queue is single and in-order, so no submit that could still touch the block is outstanding.
- **Cap:** `NVMTL_MEM_POOL_MB` (default 96 MB per process; blocks > cap/2 are never parked), at most 256 blocks, oldest evicted first. A 1 s utility-queue timer frees blocks older than `NVMTL_MEM_POOL_AGE_MS` (default 2000). An allocation failure empties the pool and retries.
- Sysmem-spilled, placed and residency-moved (res1) images bypass the pool. A side table (VkDeviceMemory -> type/size/align) is forgotten on every other free path, so a recycled handle value can never pick up stale metadata.
- **Kill switch:** `NVMTL_MEM_POOL=0` (verified: logs "pool off", 2560x1600 create back to 4.4 ms p50). 0001 `NVMTL_WRITERS_LOCK` and 0002 `NVMTL_GSUB_DEFER` are unchanged.
- Reused memory keeps the previous image's bytes from the same process. Metal leaves new texture contents undefined.

### Before (live) -> after (staged), isolated process via libredir MTL_PLUGIN_OVERRIDE; create / create+render(clear)+release, ms
| Texture | live create p50 / p95 / p99 | pooled create p50 / p95 / p99 | create+render+release p50 live -> pooled |
|---|---|---|---|
| 512x512 | 0.018 / 3.23 / 4.38 | 0.029 / 0.083 / 0.44 | 0.069 -> 0.099 (p95 3.59 -> 0.23) |
| 3840x256 | 1.48 / 2.75 / 4.06 | **0.023 / 0.053 / 0.080** | 1.60 -> 0.098 |
| 1920x1200 | 2.64 / 5.45 / 6.91 | **0.014 / 0.052 / 0.061** | 2.71 -> 0.073 |
| 2560x1600 | 4.89 / 8.83 / 12.36 | **0.008 / 0.047 / 0.080** | 4.94 -> 0.036 |
| IOSurface 2560x1600, same surface, wrap | 0.027 / 0.295 / 0.42 | 0.022 / 0.115 / 0.44 | 0.177 -> 0.149 |
| IOSurface x4 rotating, wrap | 0.026 / 0.071 / 9.6 | 0.051 / 0.102 / 31.7 | 0.175 -> 0.214 |

The IOSurface wrap is already zero-copy and cheap. Its p99 is the first wrap of each of the 4 surfaces: 4 of 120 samples, noisy, and not touched by the pool.
The earlier "IOSurface create+wrap 6.6 ms" was dominated by IOSurfaceCreate plus a fresh kernel BO import, not by the wrap.

### Stress / memory
- 2 threads, 15 s, 8 textures in flight per thread (512x512, 3840x256, 1024x768, 640x480, 256x256), clear + blit readback, and every one of them verified.
  - Live: 14,864 iterations, 0 corrupt.
  - Pooled: **81,256 iterations (5.5x), 0 corrupt**, 0 crashes. Pool census showed 1 lookup where the GPU was still busy (correctly refused).
- GPU memory of the test process (ioreg MeowXE3GPUClients):
  - Live: 70-72 MB under stress -> 54 MB after.
  - Pooled: 126-138 MB under stress (pool <= 96 MB cap) -> **64 MB within ~4 s of going idle** (age trim works).
  - CPU footprint is unchanged (7.6 vs 9.4-10.3 MB).

### Kernel (MeowXE3.kext) diagnosis: static only
Kernel stacks could not be sampled: dtrace profile -> "invalid kernel access" (SIP).
Source: Mac build host `/private/tmp/meow-build-1020/kernel-work/build/gpu-src/` (Linux 6.14 xe + FreeBSD drm-kmod TTM + xkpi shim).

Path: `DRM_IOCTL_XE_GEM_CREATE` -> xe_bo_create_user -> TTM `ttm_pool_alloc` (drm-kmod ttm_pool.c), which does three things:
1. It asks `alloc_pages_node(__GFP_ZERO, order)`, high orders first (line 530: order = min(MAX_PAGE_ORDER, fls(n))).
   In the shim, an order>0 request is `vm_page_alloc_noobj_contig` -> `backing_alloc(BK_RUN, contiguous)` -> `IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kIOMemoryPhysicallyContiguous)` + `prepare()` (xnu/nmx_vm.cpp).
   That is a physically contiguous, wired XNU allocation per 2-4 MB run. It then does a `pmap_find_phys` per page and per-page registry inserts under one global spin lock (`backing_register`).
2. It zeroes each 4 KB page separately through the cached kernel view (`page_prepare`: bzero(PAGE_SIZE)).
3. `ttm_pool_apply_caching` -> `set_pages_array_wc` (ANV/xe device-local BOs on an iGPU are WC) -> `pmap_page_set_memattr` -> `pmap_invalidate_cache_range` per page.
   That is a clflush of every cache line just written by the bzero: 262,144 clflushes for 16 MB.

Zero-fill (~1.5 ms/16 MB) + clflush of the same lines (~2-3 ms) + contiguous IOBMD allocation/wiring ≈ the measured 4.9 ms for 16 MB (~3.3 GB/s).
The breakdown is inferred from source plus the user-side sample (168/173 samples in the GEM-create ioctl). It is not kernel-profiled.

**Kext fix (next, needs a rebuild + reboot), ~200-300 lines in xkpi bsdcompat/src/nmx_page.c + xnu/nmx_vm.cpp:**
- (a) Zero pages that are going WC with non-temporal stores (movnti/movntdq + sfence). Those bypass the cache, so `pmap_page_set_memattr` can skip the clflush when the page was NT-zeroed (flag on the vm_page). Removes the double pass.
- (b) Serve TTM order>0 requests from the existing 2 MB chunk pool (non-contiguous is fine for xe on an IOMMU-less iGPU with PPGTT), or clamp ttm_pool's max order, instead of `kIOMemoryPhysicallyContiguous` IOBMDs.
- (c) Keep a small pool of pre-zeroed, already-flushed WC pages (refilled by a low-priority thread) so GEM create pops pages without touching them.
- (d) Batch `backing_register` and avoid a per-page `pmap_find_phys` for contiguous runs.

Expected: GEM create for 16 MB from ~5 ms to well under 1 ms. That helps first-time allocations and every process; the userspace pool only helps repeats.

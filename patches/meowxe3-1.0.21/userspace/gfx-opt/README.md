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

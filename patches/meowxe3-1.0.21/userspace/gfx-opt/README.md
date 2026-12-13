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

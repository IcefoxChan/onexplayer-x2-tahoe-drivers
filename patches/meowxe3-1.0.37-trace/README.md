# MeowXE3 1.0.37 drop tracer + MeowXE3Accel 1.0.26 + NVMTL gfx-opt 0026 marks; MeowXE3 1.0.38 VBL lock

## Tracer (1.0.37 + Accel 1.0.26), always on
- Ring of 16384 32-byte records in MeowXE3 (nmx_kext.cpp nmx_tr): mach time, type, pid, a, b, GT clock (last 10 ms sample), waitboost.
- Sources: sched job push (exec, pid), job fence signalled (dma-fence.c -> sched_fence.c), syncobj wait begin/end + wake-up
  latency (fence callback -> waiter running), vblank (drm_handle_vblank), flip done (send_vblank_event), async flip start/queued,
  GuC min/max sets, boost on/off, AGPM setAttribute; Accel: WS panel transaction, frame ready (GPU wait), skipped, gpurot flip,
  transaction blocked; marks via debug.nmxtrace_mark (NVMTL 0026: commit/cb-done; WindowServer's and Chrome's writes are refused, so no marks yet).
- Drop snapshot in kernel: pipe-0 flip-done gap > 40 ms with median of last 16 gaps 14-36 ms -> 1024 records copied to one of 16 slots.
  Note: send_vblank_event also fires for non-flip events, so the kernel snapshot over-triggers; use nmxcollect/nmxanalyze.
- Read: debug.nmxtrace_ring, debug.nmxtrace_drops (opaque); off: sudo sysctl debug.nmxtrace=0 (persist: /etc/meowxe3-gfx.conf debug.nmxtrace=0).
- Tools (X2 ~/sbtest/trace): nmxdrops (slots / -r MS raw), nmxcollect.py SECS OUT (sudo; polls the ring 1/s, no loss), nmxanalyze.py OUT
  (panel frames txn->ready->aflip->flip, flip-gap histogram, drop classification, chrome/WS bursts, txn phase vs hw vblank, VBL tick phase).

## 1.0.38 VBL lock
- The panel IOFramebuffer VBL (WindowServer's vsync) was a free-running thread_call timer ("60 Hz timer as the VBL until the display
  interrupt is wired"), never aligned to the panel's real vblank. Now each tick is put on the grid of the last hardware vblank (pipe 0)
  + meowxe3-vbl-phase-us. Trace type 13 per tick. Off: sudo nvram meowxe3-vbl-lock=2 (live, ~1 s). 86-88% of ticks within 1 ms of hw vblank.
- A/B during windowed YouTube (25 s each, on/off/on): flip-gap stdev 16.1/16.0/16.5 ms, WS txn cadence unchanged -> no measurable effect. Kept on.
- thread_call_allocate_with_priority is not exported to this kext (AuxKC link failed rc 31): plain thread_call kept.

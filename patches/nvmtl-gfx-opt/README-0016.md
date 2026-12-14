# NVMTL gfx-trails 0016: cross-queue commit order for G-SUB submit-ahead (cursor-trail root cause)

Live on the X2 since 2026-12-14 11:51 PST (14:51 ET), deployed with deploy42.sh; user confirmed: trails completely gone, incl. max-size pointer.
Base: 0015 (w0015/plugin 644c88f). Tree: X2 ~/sbtest/build-gfxopt/w0016/plugin (local git e8f7ff7). Only NVMTLEventSync.m changed.
Binary (unsigned build): ~/sbtest/build-gfxopt/w0016/NVMTLDriver.0016 sha256 d0c07e8c96e31145e1f43ce98736b363b57f6767c9c28dfd958ab5017f508ca2; deployed (ad-hoc signed) 66b73db6034dc581...
Build: same clang line as 0012/0015 (build44.sh CF/FW, unity NVMTLDevice.m), 333 warnings (unchanged).

## Root cause
- With MeowXE3 1.0.27 the hardware cursor plane works for normal sizes, but WindowServer never offers images above 256x256 (max seen 256x256, shrunk=0) and draws the enlarged (shake / large accessibility size) pointer in SOFTWARE, composited into its frames.
- WindowServer composites from 2+ MTLCommandQueues: backing 3840x2400 (double-buffered, TextureCopy of last damage + redraw), panel surface 2560x1600 (GPUPass scale of damage, then a separate command buffer TextureCopy of the previous panel buffer's damage).
- NVMTL's G-SUB ahead pass walked pending command buffers queue by queue and submitted each queue's whole backlog, so a later commit on one queue could reach the GPU before an earlier commit on another. Metal orders tracked resources across all queues by commit order; the copy then read a buffer before/after the frame that updated it -> old cursor pixels left in S (S==C, so not the rotation path).
- Evidence: stale cursor in S reproduced on the desktop (trail_snap S==C, residue persisted >2.5 s); standalone tests/wstest.m (WS pattern, moving box): 1 queue = 0 stale px; 2-3 queues = 4k-89k stale px with 0015; NVMTL_G79_OFF=sub or NVMTL_ASYNC_COMMIT=0 = 0; 0016 = 0 in all runs; 0016 with NVMTL_XQ_ORDER=0 = stale again. WindowServer log after deploy: "ordered passes had unsubmitted work of 2+ queues pending" (WS really is multi-queue).

## Fix
- Ahead pass walks the pending list in commit order. A command buffer that cannot be submitted yet (event wait, host-pointer hold, capacity, earlier uncommitted reservation on its queue) blocks its queue and every later command buffer sharing a resource (IOSurface id / texture root / buffer).
- nvmtlAdvancePart's held-part submit path obeys the same rule (nvmtl_xq_must_wait).
- Deadlock guard: a blocker waiting on an event that a pending part signals holds nothing. tests/evtest.m (cross-queue event wait/signal, CPU signal, third-CB signal) passes; fetchtest unchanged.
- Off switch: touch /var/db/nvmtl-xq-order-off (or NVMTL_XQ_ORDER=0), then reboot.

## Rollback
bash ~/sbtest/deploy42.sh ~/meowxe3-backups/nvmtl-pre-20261214-115052/NVMTLDriver (= 0015), then reboot.


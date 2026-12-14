# gfx-gpurot 2: fixes the 100 ms direct-flip stall, makes the latch re-armable, and adds an idle re-copy for cursor trails (MeowXE3 1.0.24 + MeowXE3Accel 1.0.20)

**Status (2026-12-14):** built. kmutil resolves both kexts on the X2 (0 missing symbols). The external-symbol list is identical to 1.0.21. **Not installed.**
NVMTL is unchanged (0010 is already live).

## 1. The 100 ms stall (root cause)
Test on 1.0.23: 119 companion flips, then `direct scan-out on head 0 failed (0, 100 ms)` and the "off until restart" latch.
`debug.nmxaccel_gpu_rotate_flip_us` = 4,568,709 us for those 119 flips, which is **~38 ms per flip**. That also explains the ~24 flips/s.

Each GPU-rotated companion is an imported, page-scattered buffer: 16 MB in **4000 separate 4 KiB runs**. xe has no GGTT node for such a
buffer, so **every plane commit pinned it again**. In `xe_fb_pin.c __xe_pin_fb_vma_ggtt`, that means a new GGTT node plus one PTE per page.
Each PTE comes from `xe_bo_addr` -> `xe_res_first_sg`, which walks the scatter list **from its start**. That is O(pages x runs),
about 8 M list steps per commit. The unpin of the buffer it replaced then cleared another 4000 PTEs. The slot buffers (contiguous stolen
memory, one run, a GGTT node of their own) never pay any of this, which is why plain flips take <1 ms of work plus vblank.
The vblank wait, PLANE_SURF latching and fences are not the cause.

**Fix (NMXGPU):** `direct_make` maps the imported buffer into the GGTT **once**. The mapping is uncached, walks the scatter list
linearly, and is stored as `bo->ggtt_node` (`nmx_xe_fb_persist` in `override/xe/nmx_xe_module.c`, reached from the bridge through
`nmx_xe_fb_persist_hook`). The plane pin then reuses that node, and its unpin leaves it alone. Expected commit time: the vblank wait (<= 8.3 ms)
plus microseconds. The bridge also logs commit stats (1st, 120th and 7200th commit: last/avg/max us).

## 2. Re-arming the latch
NMXGPU (1.0.24) clears `direct_off` when NMXAccel sends `nmxScanoutSurface` with the new flag `NMX_SCANOUT_REARM` (0x200).
NMXAccel (1.0.20) sends it at the next companion flip after `sudo sysctl debug.nmxaccel_direct_rearm=1`. You can retest without rebooting.
(1.0.23 has no such entry point: its latch can only be cleared by a reboot.)

## 3. direct_flush_us read 0
That counter belongs to the 1.0.18 upright direct path. The companion flush is counted in `debug.nmxaccel_gpu_rotate_flush_us`:
923,747 us over ~1174 calls = **~0.8 ms per frame** (CLFLUSHOPT of 16 MB). The flush ran on every frame; nothing was skipped.

## 4. Source size
`gpu_rotate_info` showed a 2560x1600 source although the UI is 1920x1200 @ 2x (3840x2400). WindowServer's panel framebuffer
surfaces are timing-sized (2560x1600): WindowServer itself downsamples the 3840x2400 backing into them. The rotate pass is therefore 1:1, with no resampling.

## 5. Cursor trails with ordered flips (debug.nmxfb_blob_ordered=1)
Ordered mode copies each panel surface **once**, when its transaction's command buffers are published. The 60 Hz front-buffer
re-copy is off in ordered mode (it tore with unfinished frames). Anything written into that surface after the copy, while it stays on the
panel, never reaches the panel until a later frame of the same surface rewrites those pixels. That shows up as stale cursor-area tiles that
a dragged window clears. Examples of such writes: work committed after the transaction's NMXPending, a cursor-only update, or late write-back.
The kernel never writes into the surfaces, and every copy is a full frame, so missing damage rects cannot cause this in the kernel path.

**Fix (NMXAccel 1.0.20, `debug.nmxfb_settle_ms`, default 40):** after the last ordered frame of a burst, once the panel has been
idle for 40 ms (no newer transaction), and only if the surface on the panel has everything committed into it published, that surface is copied again once
(this ordinary copy goes through the back buffer and a vblank flip, so it cannot tear). There is no extra work during motion.
**Diagnostic:** `debug.nmxfb_settle_verify=1` checksums each ordered frame (~1 ms of CPU) and re-copies only surfaces that changed
after their copy. `debug.nmxfb_settle_copies` vs `debug.nmxfb_settle_checks` then shows how often late writes happen.
If late writes happen *during* motion too (trails visible while moving), the next step is in NVMTL: number the cursor command buffer into the transaction.

## 6. Tearing while scrolling in Chrome (checked)
The copy path does **not** write the visible buffer. 20,618 of 20,737 panel frames went into NMXGPU's back buffer and were flipped by a blocking atomic commit
(`debug.nvaccel_iop_panel_flips`). PLANE_SURF latches at vblank, so the flip lands at vblank. The `initFramebufferResource ... over the LIVE SCANOUT`
log line is WindowServer's framebuffer *resource* aliasing slot 0; it is not where the frames are copied. Companion direct flips use the same
`drm_client_modeset_commit`, so they are vblank-latched too. A more likely cause of what the user sees is uneven frame pacing: a ~4 ms CPU copy plus the
ordered wait gives ~87-91 fps on a 120 Hz panel (frames alternating 1 and 2 vblanks). The GPU-rotated path is meant to remove that.

## Install (needs approval; reboot)
```
mkdir -p stage2 && tar xzf MeowXE3-1.0.24-gpurot2-kexts.tgz -C stage2 && cp ../gpurot-deepfix1/install.sh ../gpurot-deepfix1/rollback.sh stage2/ && stage2/install.sh
sudo reboot
```
(install.sh now rebuilds the AuxKC with all 5 AuxKC kexts: MeowXE3, Accel, AGDC, IntelPCIeBluetoothTransport, MeowNPU.)

## Test (after login)
```
sudo sysctl debug.nmxfb_blob_ordered=1                  # trails test: move the cursor, stop; trails should clear within ~40 ms
sudo sysctl debug.nmxfb_settle_verify=1                 # optional: count late writes
sysctl debug.nmxfb_settle_checks debug.nmxfb_settle_copies
sudo sysctl debug.nmxaccel_gpu_rotate=1                 # GPU rotate + direct flips
sysctl debug.nmxaccel_gpu_rotate_flips debug.nmxaccel_gpu_rotate_refused debug.nmxaccel_gpu_rotate_flip_us debug.nmxaccel_gpu_rotate_flush_us
log show --last 2m --style compact --predicate 'sender == "MeowXE3" AND eventMessage CONTAINS "direct scan-out"'   # commit stats
sudo sysctl debug.nmxaccel_direct_rearm=1               # after any "off until restart": re-armed at the next companion flip
sudo sysctl debug.nmxaccel_gpu_rotate=0                 # back to the CPU copy at once
```
Pass: flips about 1 per frame (~120/s with motion), flip_us/flips <= ~9000, refused stays 0, no "off until restart".

## Files
`kernel/gpurot2-*.diff` (against 1.0.21 / Accel 1.0.19), `kernel/gpurot2.py`, `accel2.py`, `trails*.py` (the patch scripts), `kernel/build-meowxe3-v2.sh`, `SHA256SUMS`.

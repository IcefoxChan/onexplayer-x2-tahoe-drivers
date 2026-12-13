# MeowXE3 1.0.22 (staged, not yet live) + NVMTL gfx-opt 0005

## Kernel: faster GPU memory allocation (`1.0.22-kernel-alloc.diff`)
Built on the Mac host in /private/tmp/meow-build-1020 (1.0.21 tree + this diff), `build-guest.sh all` then `rt`: 0 compile failures,
NMXGPU sha256 f6ab0a014d897b11cb588efce1fc4eb08afc2f9f71edeece5b404b1e502eaea9, UUID 6E755078-7EB7-32BB-A012-5E8FD2CB68B5,
_kmod_info present, nindirectsyms 48 (same as live 1.0.21).
- Pages handed out zeroed are zeroed with non-temporal stores (movnti + sfence), marked NMX_PG_NTCLEAN; pmap_page_set_memattr skips the
  64-clflush walk for such a page (no cached line can exist). nmx_clear_page (TTM pool recycling) also zeroes non-temporally, no flush.
- TTM page order capped at 0: every TTM page comes from the 2 MB chunk pool + its free list (recycled without going back to xnu) instead of
  one physically contiguous IOBufferMemoryDescriptor per order>0 run. NVRAM `meowxe3-ttm-contig=1` restores the old contiguous orders.
- NOT done in this round: prezeroed page pool with background refill, batched page registration.
- Validation on X2: `kmutil create -n aux` into /var/tmp from a copy of /Library/Extensions with this kext swapped in: rc 0, all symbols
  resolve; the collection differs from the live AuxKC only by MeowXE3 1.0.21 -> 1.0.22 (MeowNPU kept).
- Staged at X2 ~/sbtest/stage1022/MeowXE3.kext. Needs AuxKC rebuild + COLD power-cycle (warm reboot currently hangs, see NPU worker).

## Userspace: gfx-opt 0005 (`gfxopt-0005-windowserver-no-pool.diff`), LIVE since 2026-12-13 13:34 ET
The image memory reuse pool (0004) is off in WindowServer unless NVMTL_MEM_POOL=1. Reused memory keeps the previous image's bytes;
before the pool WindowServer only ever got fresh, kernel-zeroed memory. Suspected link to the "cursor remnants" report (software cursor:
IOFBCursorInfo is empty, no hardware cursor plane). Takes effect in WindowServer at the next login. Apps keep the pool.
Rollback: `~/sbtest/deploy42.sh ~/meowxe3-backups/gfx-opt-20261213/staged/NVMTLDriver` (0004 only) or `.../live/NVMTLDriver` (pre-gfx-opt).

## 2026-12-13 13:44-13:51 ET results on X2 (1.0.22 live in AuxKC)
- pb loops, NVMTL_MEM_POOL=0 (kernel path only), p50/p95 ms: 2560x1600 4.61/8.34 (1.0.21: 4.89/8.83), 1920x1200 3.07/5.11 (2.64/5.45),
  3840x256 1.33/2.40 (1.48/2.75). Kernel-side gain only 0-15%. Pool on: 2560x1600 0.022/0.044, 1920x1200 0.022/0.045, 3840x256 0.021/0.053.
- spindump of xe_gem_create: ttm_pool_alloc -> vm_page_alloc_noobj; ~40% of it is lck_spin_lock spinning on nmx_page.c pg_lock
  (contended slow path), the rest the NT zero loop. Next fix: batch page alloc/free under one lock hold, find the other lock holder.
- UNSTABLE: X2 rebooted unexpectedly twice (logs stop ~10:46:30 and ~10:50:25 PST, SMC cause 5, no .panic written), each right after a
  GPU alloc benchmark on 1.0.22 (pb big + spindump; pb stress). The NPU worker was also active both times, so not yet attributed.
- Rollback started: /Library/Extensions/MeowXE3.kext is 1.0.21 again (bad copy in ~/meowxe3-backups/bad-1.0.22), but kmutil load
  refuses (rc 27, needs System Settings approval again), so the AuxKC still holds 1.0.22 until the user approves and kmutil load reruns.

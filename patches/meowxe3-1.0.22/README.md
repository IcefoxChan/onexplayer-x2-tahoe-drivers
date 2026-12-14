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

## 2026-12-13 23:27-23:42 ET: bisect on 1.0.21 (NPU idle) + first GUI probes
- MeowXE3 1.0.21, MeowNPU 0.2.1 loaded but off (no meownpu-ctl run). 3 rounds of the same benchmarks that preceded the two 1.0.22
  reboots (pb stress pool on/off, pb big, pb loops) from 23:27:15 to 23:30:26 ET, plus 2x (pb big + spindump) at 23:31: NO reboot.
  stress: 69,952 / 92,944 / 63,472 frames pool-on and 15,784 / 12,752 / 10,832 pool-off, CORRUPT 0 in all runs.
  1.0.21 pool-off create p50/p95 ms: 2560x1600 4.31-6.20 / 7.29-9.09, 1920x1200 2.41-4.09 / 3.95-5.89, 3840x256 1.24-2.07 / 2.24-2.98
  (1.0.22 measured 4.61/8.34, 3.07/5.11, 1.33/2.40: inside 1.0.21's run-to-run spread, so the 1.0.22 gain is noise).
- WindowServer: ~57 "Invalid display 0x1e0288c0" per minute after login; CoreAnimation "synchronize timed out ... req rN" and
  "timed out fence" errors (WindowServer waited for a client context's commit/fence and gave up: synchronized transactions such as
  fullscreen / resize transitions then snap instead of animating). Lead for the missing animations.
- AV1 hw decode (AVAssetReader, 1080x1920 30 fps): first frame 4.9 s in a fresh process (decoder cold load), 0.44 s warm; steady
  state p50 1.2-1.4 ms, p99 5-8 ms per frame. Lead for the stutter at video start.
- MeowXE3GPUClients: mediaanalysisd 265 MB GPU memory right after login.
- Screen Recording works through Terminal; Accessibility is not granted (no keystrokes/mouse), so the fullscreen toggle and scroll tests did not run.

## 2026-12-14 00:46-00:50 ET: UI animation measurements (1.0.21, NPU 0.2.2 off)
Tool: ~/sbtest/gui/ds (display stream logger, every WindowServer composite with wall time + dirty area), run from Terminal.
- QuickTime fullscreen ENTER (ctrl-cmd-F 00:49:27.964): Dock drives the animation (log: progress 0.0->1.0 over ~380 ms, then
  "Space display finished animating"), so it is not skipped; but WindowServer composited only 24 full-screen frames in ~550 ms,
  frame gaps 20-56 ms (~35-45 fps on a 120 Hz panel), then partial updates. EXIT: 27 full-screen frames in ~560 ms, gaps 8-49 ms.
  No CA "synchronize timed out"/"timed out fence" during these toggles. => the animation plays but at a third of the refresh rate.
- QuickTime AV1 playback (windowed, 30 fps): 29.4 fps, interval p50 33 / p99 40 ms, one 316 ms stall.
- "Failed to create /var/folders/zz/.../C/nvmtl-mesa for shader cache (Permission denied) - disabling" printed by a Metal process
  started from Terminal: the Mesa shader disk cache path resolves to the zz (root) folder for some user processes, so those processes
  recompile every pipeline on first use (hitch on the first run of each animation). To fix in NVMTL: use the caller's own
  confstr(_CS_DARWIN_USER_CACHE_DIR).
- X2 dropped right after a spindump of WindowServer (00:50 ET); it also dropped 13:46 ET on 12-13 about a minute after a spindump on
  1.0.22. Stackshot under MeowXE3 is now a suspect; avoid spindump until checked.

## NVMTL gfx-opt 0006 / 0007 (2026-12-14, ET)

### 0006 - inherited unwritable Mesa shader-cache dir (deployed, verified)
loginwindow runs as root with no HOME, so NVMTL set MESA_SHADER_CACHE_DIR to root's /var/folders/zz/.../C/nvmtl-mesa.
loginwindow's setupEnvironment then copied that variable into the user's gui/501 launchd domain, so apps launched by
loginwindow at login (Safari, Chrome, Terminal, and any shell started from Terminal) got a cache dir they cannot write.
Mesa printed "Permission denied ... disabling" and recompiled every shader on every launch.
Fix: an inherited MESA_SHADER_CACHE_DIR this process cannot write is dropped, so the normal per-user path applies.
Check: Metal compile test in Terminal: 1051 ms on the first run, 468 ms on the second (cache hit), ~/.cache/mesa_shader_cache = 9.5 MB.
Settings, its extensions, iconservicesagent and Dock/Finder (after relaunch) never carried the bad variable.

### 0007 - persistent VkPipelineCache for WindowServer (deployed; takes effect when WindowServer restarts)
WindowServer runs with real uid root and effective uid _windowserver. Mesa's disk cache turns itself off when geteuid() != getuid().
Reproduced: a ruid 0 / euid 88 test wrote 0 cache files, and a uid 88 test wrote 6. WindowServer's nvmtl-mesa dir was empty (0 files).
So every CoreAnimation pipeline gets recompiled on every boot. A light WindowServer sample (2 s, 5 ms) taken during a Finder
fullscreen transition showed ~56 samples (~0.3 s) of CA::OGL::MetalContext::create_pipeline_state -> anv brw_preprocess_nir.
Fix: when ruid != euid (or NVMTL_PCACHE=1), NVMTL creates a VkPipelineCache at device creation, loads
<cache dir>/nvmtl-pcache-<prog>.bin, uses it whenever the caller passes no cache, and saves it (tmp + rename) 3 s after new pipelines are created.
Turn it off with NVMTL_PCACHE=0. Verified under ruid 0 / euid 88: the cache saves, then reloads in the next process.
Rollback: deploy42.sh ~/meowxe3-backups/nvmtl-pre-20261213-223321/NVMTLDriver (= 0006).

### UI animation frame counts (ds tool, 120 Hz panel, 3840x2400)
Finder fullscreen enter 48 fps / exit 41; Safari fullscreen enter 52 / exit 46; minimize (genie) 25; un-minimize 41;
Mission Control open 29 / close 22; app open zoom (Calculator) 49 / quit 66; Apps (Launchpad) open 56 / close 58;
Space switch 57-80; Dock magnification 67. All of them play, and none is skipped.
Safari scroll 71-72 fps (p99 28-31 ms, one 164 ms hitch); cursor movement 101 fps, max gap 24 ms.

### System Settings (after 0006)
The window appears 1.5-1.9 s after open (2.6 s on the first launch after boot). Sidebar icons are already present in the first window frame.
A warm pane switch (Sound) shows full content within ~0.3-0.4 s. The Settings main thread shows 0 Metal/NVMTL samples and is
mostly blocked in mach_msg (IPC). iconservicesagent did the GPU icon rendering (CoreImage kernel compiles, NVMTL pipeline/library creation, RenderBox)
only on the first launch after boot. Later launches had 0 such samples (icons cached).
Each pane visit starts a new extension process (4 Sound.appex instances were seen).


## NVMTL gfx-opt 0008 + post-reboot checks (2026-12-14 ~01:50 ET)
- 0007 is live in WindowServer: after the 01:36 ET reboot it loaded 0 KB (first run), then saved 58 KB -> 1.17 MB -> 1.6 MB to
  .../C/WindowServer/nvmtl-mesa/nvmtl-pcache-WindowServer.bin. The reload is checked on the next WindowServer start.
- The login transition (01:40 ET login) ran: snapshot -> wait for Dock desktop-ready (3.0 s) -> _performLoginTransition -> snapshot fade 0.8 s.
  CoreDisplay also did a full display mode set during login (IOFBSetDisplayModeAndDepth 0x80001003, 0.7 s, "Reconfiguration started/finished"),
  and WindowServer timed out 0.25 s waiting for loginwindow to answer kCGSDisplayWillReconfigure. No CA "synchronize timed out" / fence errors.
- loginwindow does run through NVMTL. Its Mesa cache never worked: it creates its device as root, then runs with ruid root / euid 501
  after login, and its root-owned nvmtl-mesa held only an index. 0008 turns the persistent pipeline cache on for loginwindow too. It keeps the
  file fd opened as root, so saves still work after the euid drop (access() checks the real uid, so it always writes through the fd).
  Verified with a test binary named loginwindow (root -> seteuid 501 -> new pipeline): 6 KB saved in place, then reloaded.
  Needs a logout/login to take effect.
- Re-measured after the reboot (ds, 2 rounds): Finder fullscreen 44/31 and 33/30 fps (before 48/41); genie 20-21 / 26-34 (before 25/41);
  Mission Control 16-22 / 18 (before 29/22). No improvement. Steady-state frame rate is not limited by shader compiles; the persistent cache only removes first-use stalls.


## Cursor trails: cause + NVMTL gfx-opt 0009 (2026-12-14 ~02:10 ET)
- The panel has no hardware cursor (IOFBCursorInfo = ()), so WindowServer composites the cursor into its frame. Its framebuffers
  are NVMTL host surfaces (images over the IOSurface pages; the CPU/GPU coherency test coh/coh2 found 0 stale pixels).
  NMXAccel copies each presented frame whole (rotated 270, ~4.1 ms CPU) into one of NMXGPU's 3 scan-out buffers, then flips.
- With ordered flips (debug.nmxfb_blob_ordered=1, the default), WindowServer does not wait for the GPU. NMXAccel copies once the surface's
  NMXPublished >= NMXPending. NVMTL set NMXPublished after the FIRST submission part that wrote the surface finished, not after the whole
  command buffer. So the copy could catch a frame whose later parts (the cursor / AccessComplete passes) were still drawing.
  That leaves old cursor arrows not yet erased, or half-drawn cursor fragments, on the panel until the next present. A full
  recomposite (dragging a window over the area) repairs it. This matches the user's report.
- 0009 (BROKEN, superseded by 0009b below): publish only when every part of the command buffer is done, for all of _surfAll (NVMTL_PUBLISH_PER_PART=1 = old behaviour).
  Deployed; WindowServer loads it on its next start (logout/reboot). Rollback: ~/meowxe3-backups/nvmtl-pre-20261213-230933 (= 0008).
- Live diagnostic until then: sudo sysctl debug.nmxfb_blob_ordered=0 (WindowServer waits for the whole command buffer before presenting,
  so no early copies; costs some fps). Set at ~02:09 ET. Revert with =1 after 0009 is live.



## 0009 broke the panel; 0009b fixes it (2026-12-14 ~02:35 ET)
- 0009 was WRONG. After a reboot the panel stayed on the boot progress bar. NMXAccel logged "panel frame of surface 0x1/0x2 NOT published ...
  NMXPublished 0". A command buffer has two last-part success paths in NVMTLEventSync.m: nvmtlAdvancePart's "_nextPart >= _parts.count" branch,
  and the end of the per-part completion ("if (_nextPart == _parts.count) [self nvmtlFinishExecution:nil]"). 0009 published only on the first.
  WindowServer's frames finish on the second, so they were never published. Rolled back to 0008 at ~02:20 ET.
- 0009b (gfxopt-0009b-publish-at-finish.diff, which replaces 0009) publishes in nvmtlFinishExecution. That is the single exit of every command buffer:
  the status becomes Completed or Error only there. It runs after any still-in-flight parts are finished, publishes every _surfAll surface once
  (_pubDone), and does so on error paths too, so a fence can never stay unpublished. NMXPublished never moves backwards. NVMTL_TEST_ORDERED=1 lets a
  test process take the ordered path without the live sysctl. NVMTL_PUBLISH_PER_PART=1 restores the old per-part publish.
- Tested without touching WindowServer: ~/sbtest/pubtest/pt.m (IOSurface render target with 1-, 2- and 3-part command buffers, 50 each, a completed-handler
  check, and 40 pipelined command buffers). NMXPublished == NMXPending after every one. RESULT PASS, 0 failures. Deployed at 23:26 PST (backup nvmtl-pre-20261213-232646 = 0008).
  WindowServer still runs 0008 until its next start. With debug.nmxfb_blob_ordered=0 (live now), 0009b behaves exactly like 0008.

## Login animation (02:23 ET login)
- The login screen runs in the system display mode (/Library/Preferences/com.apple.windowserver.plist: 1280x800@2x = 2560x1600, mode 0x1).
  User chen's mode (ByHost) is 1920x1200@2x scaled = 3840x2400 (mode 0x80001003). So at sessionDidLogin WindowServer does a full display
  reconfigure (23:23:06.415 -> 07.058). loginwindow times out twice on the 0.25 s will/did-reconfigure replies, and loginwindow has to rebuild its
  snapshot window for the new mode (07.138). The kext side is cheap (MeowXE3 just retargets the HiDPI scaling, 2 ms; no timing change). The mode really
  differs, so "skip the modeset when unchanged" does not apply.
- loginwindow's own GPU use is nil: it only creates the device (pcache "loaded 0 KB", never saved, because it builds no pipelines). The 0.57 s fade
  (hideSnapshotWindows 09.976 -> closeSnapshotWindows 10.546) is WindowServer compositing while the Dock, Finder and wallpaper start, so very few frames reach the panel.
- Proposed fix (not installed): ~/sbtest/loginmode/install.sh copies chen's display set into the system plist's DisplayAnyUserSets, so the
  login screen already runs 1920x1200@2x and no reconfigure happens at login. Rollback: rollback.sh. Takes effect at the next WindowServer start.

## Re-measured with ordered=0 live (02:29 ET, ds, 2 rounds)
- Finder fullscreen 33/25 and 24/22 fps; genie 18/20 and 17/26; Mission Control 19/16 and 23/(none). This is lower than in ordered mode (44/31, 20-21/26-34,
  16-22/18), which is the cost of WindowServer waiting for the whole command buffer.

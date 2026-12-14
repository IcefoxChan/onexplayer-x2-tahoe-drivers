# MeowXE3Accel 1.0.23: cursor-trail diagnostics + front follow (on top of Accel 1.0.21; MeowXE3 stays 1.0.25)

Live on the X2 since 2026-12-14 06:57 ET (UUID D16177E1). Backup of the previous kexts and AuxKC: ~/meowxe3-backups/pre-gpurot-20261214-035650.

## Changes
- debug.nmxfb_trail_snap / debug.nmxfb_trail_result (diagnostic, read-only):
  - 1 = baseline;
  - 2 = compare with the baseline;
  - 3 = compare the presented WindowServer surface (S) with the companion on the panel (C) through the rotation; map0 is the correct mapping;
  - also prints S's NMXPublished / NMXPending / NMXRotDone / NMXRotSurf and the difference against every mapped companion;
  - 0 = free.
- debug.nmxfb_rot_repair (default 0): at idle, if C differs from S, re-copy S with the CPU.
- debug.nmxfb_front_follow (default 1):
  - for 600 ms after each frame, checks the panel surface every 2 ms;
  - once newer work in it is published, flips its newer companion, or copies S if there is none;
  - counters: nmxfb_follow_flips, nmxfb_follow_copies, nmxfb_follow_ticks.

## Findings (Accel 1.0.22 diagnostic, 2026-12-14 06:47-06:52 ET)
- At idle, S matched C in most checks.
- About 1 in 3 caret-blink frames: the companion on the panel was one frame behind S. The S/C mismatch was 46 px.
- So during motion, the panel can show a frame without WindowServer's latest writes (e.g. the old cursor erased late), which shows up as trails.
- Only the idle settle copy cleans this up, and only with debug.nmxfb_settle_verify=0. verify=1 samples just 1/32 of the pixels and misses cursor-sized changes, so it should stay at 0.
- Not yet established: whether this is late work after the transaction (fixed by follow) or an NVMTL barrier hazard before the rotate pass.
  - In the hazard case, the fix is nvmtl_gpurot_encode: nvmtl_g79_flush + nvmtl_vk_cmd_barrier before the dispatch.
  - Background: the first-dispatch barrier can be the narrow c2c barrier, and img_to skips the barrier when the layout is unchanged.
- The framebuffer advertises no hardware cursor (IOFBCursorInfo = ()), so WindowServer draws a software cursor.

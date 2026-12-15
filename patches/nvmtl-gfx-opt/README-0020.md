# NVMTL gfx-opt 0020: Chromium GPU process - "scheduled" waits for its IOSurface writes
Symptom (X2, Chrome 159): during fast scrolling the page image sometimes flashes over the toolbar/address bar.
Cause (analysis): Chrome's GPU process hands its IOSurface to WindowServer right after waitUntilScheduled. NVMTL marked a command buffer
scheduled as soon as it was submitted, so WindowServer could composite the surface while the GPU was still drawing the frame (page quads
drawn, toolbar not yet). The old opt-in NVMTL_SCHEDULE_AFTER_SURFACE_WRITES existed but was off.
Not the rotated output buffers: MeowXE3Accel 1.0.25 verifier, 300 frames in the user's session, 0 mismatched rows. The CPU flush only
"helped a bit" by slowing WindowServer down.
Change: default ON in processes started with --type=gpu-process (never WindowServer); skipped for a command buffer that waits on an event.
Switches: /var/db/nvmtl-sched-after-surf-off (off), /var/db/nvmtl-sched-after-surf-all (every app except WS), env NVMTL_SCHEDULE_AFTER_SURFACE_WRITES=1/0.
Takes effect when Chrome restarts. Rollback: ~/sbtest/deploy42.sh ~/sbtest/cpuopt/NVMTLDriver.0019

# MeowXE3 1.0.25: the panel no longer freezes when direct scan-out fails (built on 1.0.24 gpurot2; MeowXE3Accel stays 1.0.21)

Freeze on 2026-12-14 at 02:58 PST: `direct scan-out on head 0 failed (16, 0 ms; restore 16)`.
- EBUSY came from drm_client_modeset_commit -> drm_master_internal_acquire.
- iconservicesagent (root) had opened /dev/dri/card0 at 02:58:48.466 and, by Linux rules, became DRM master.
- After that, every in-kernel commit was refused: the direct flip, the restore to the copy buffer, and the panel copy flips.
- The panel stayed on a stale GPU-rotated companion, and the latch stayed on until reboot.

## Fixes
1. drm_auth.c: in-kernel clients ignore a userland master (logged once). macOS has no userland KMS compositor.
2. nmx_fb_bridge.c, when a direct commit fails:
   - the restore is retried 5x (2-3 ms apart);
   - if it still fails, home_pending is set and the restore is retried on every later call;
   - the latch re-arms by itself after 3 s (up to 20 times);
   - the error is logged by name (EBUSY / slow commit).

## Tests on the X2 (after login, gpu_rotate=1)
- 1920x1200 -> 1440x900 -> 1920x1200 switches: flips 1257->1324, refused 0.
- The same switches while a root process holds card0 (it is DRM master): flips 1325->1390, refused 0, and the log reads "a userland DRM master holds the device".

Package: MeowXE3-1.0.25-kexts.tgz, sha256 be0836b2...9940 (MeowXE3 UUID ACB64863). Installed with ../gpurot-deepfix1/install.sh. Backup: ~/meowxe3-backups/pre-gpurot-20261214-031846.

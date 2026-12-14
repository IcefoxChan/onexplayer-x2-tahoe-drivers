# MeowXE3 1.0.26: hardware cursor plane (trail fix candidate) — built, NOT installed

Why: the stale cursor "trails" at the scaled HiDPI desktop are inside WindowServer's composited surface S (its software
cursor; IOFBCursorInfo=() because MeowXE3 had no hardware cursor). With a hardware cursor plane the pointer never
enters S. Plan: x2-ci/hwcursor-plan.md; templates: NMXVGAFB setCursorImage/State, NVRMFB (deferral, premultiply).

## What changed (meowxe3-1.0.26-hwcursor.diff, applied by p126.py to the 1.0.25 tree)
- xkpi/xnu/nmx_fb.cpp (NMXGPUFB, panel head only; the external head keeps the software cursor):
  - switch: NVRAM meowxe3-hwcursor=1 turns it on; unset or 0 = off (software cursor, 1.0.25 behaviour).
  - getAttribute(kIOHardwareCursorAttribute) = 1 when on.
  - setCursorImage: convertCursorImage (32 bpp ARGB, transparent encoding), descriptor limit = 256*mode/panel
    (384 at the 3840x2400 HiDPI mode, 256 at native, max 512); premultiply; area-scale by panel/mode (2/3 at HiDPI);
    rotate to the panel (meowxe3-rotate 270 on the X2); stage 256x256. Too large (e.g. shake-enlarged pointer) ->
    hides the plane and returns Unsupported, so IOGraphics draws that image in software. Logged: first 16 images and
    every new maximum ("hwcursor: image N: WxH hot ...") and the first 16 declined sizes.
  - setCursorState: stores x,y,visible under a spinlock and kicks a coalescing thread_call; never waits on a commit.
  - worker -> nmx_fb_cursor_update(panel x,y); re-applied after display power-on.
  - counters in IORegistry property MeowXE3HWCursor on the framebuffer (images, states, declined, max-w/h,
    worker-runs, errors, plane-calls/moves/applied/hides/fails/last-err).
- xkpi/override/src/nmx_fb_bridge.c: nmx_fb_cursor_update/nmx_fb_cursor_stats. Two 256x256 ARGB8888 drm_client buffers;
  panel crtc's crtc->cursor; update_plane/disable_plane with a modeset acquire ctx (EDEADLK backoff) = i915
  intel_legacy_cursor_update fast path for moves; new image goes into the buffer not on the plane; skipped while dpms off.
- kpi/drm-kmod/drivers/gpu/drm/drm_client_modeset.c: drm_client_modeset_commit_atomic skips DRM_PLANE_TYPE_CURSOR while
  nmx_fb_hwcursor_keep (set on first use) so flips/dpms commits stop disabling the cursor plane.
- nmx_port.h (both copies): the two declarations.
- Packaged Info.plist: 1.0.25 -> 1.0.26 (only change). MeowXE3Accel stays the installed 1.0.23 (502e3a4e...).

## Build (build Mac 192.168.50.244, /private/tmp/meow-build-gpurot)
originals in bak126/; python3 p126/p126.py; build-guest.sh all out-meowxe3-126: compile failures 0, NMXGPU 7f676f3d
15531880 B, no warnings in the new code. Offline: _kmod_info present; setCursorImage/State, nmx_fb_cursor_update,
nmx_fb_hwcursor_keep present; new imports only IOSimpleLock{Alloc,Free,Lock,Unlock} (kpi.iokit); codesign --strict OK.
Link recipe identical to the installed 1.0.25 (kext/build.sh, clang -Xlinker -kext).
- MeowXE3 binary sha256 7709a2b2c37b0ecbd1f8608f0299671740f65dc99b5ef27c76e7f429e1b9a683
- MeowXE3-1.0.26-hwcursor.tgz sha256 551d3e8a1e04c8eb8872ce868b205899d64aea91c507139c7cd2427f9198e2cb
  (MeowXE3.kext + install-126.sh); staged on the X2 at ~/sbtest/hwcursor/stage-1.0.26/, copy on N5 ~/x2-ci/hwcursor-126/

## Install (X2) — not done yet
    bash ~/sbtest/hwcursor/stage-1.0.26/install-126.sh
backs up MeowXE3+Accel kexts and the AuxKC to ~/meowxe3-backups/pre-hwcursor-<ts>, replaces MeowXE3.kext only,
kmutil load -z with all 5 kexts (rc=28 = rebuilt). Then sudo -n shutdown -r now. Cursor plane still OFF: check
log "hwcursor: off" and that flips/trails behave exactly as 1.0.25.

## Turn on
    sudo nvram meowxe3-hwcursor=1 ; sudo -n shutdown -r now
(A boot sysctl via /etc/meowxe3-gfx.conf was planned, but the port owns its own sysctl tree inside MeowXE3 — a
kext-side XNU oid would link against the port's sysctl_register_oid (see xnu/nmx_diag.cpp) — so the switch is NVRAM,
read when the framebuffer is created, i.e. before WindowServer asks for kIOHardwareCursorAttribute.)

## Gate checks after the reboot
1. log show --last boot --predicate 'eventMessage CONTAINS "hwcursor"'  -> "hwcursor: ON", "2 buffer(s)", "image 1: ..."
2. ioreg -l -w0 | grep IOFBCursorInfo  -> non-empty (was ())
3. ioreg -l -w0 | grep MeowXE3HWCursor -> states and plane-moves rising when the mouse moves, plane-fails 0
4. composited frame S has no cursor (trail_snap / the S capture tool: pointer absent from S, visible on the panel)
5. shake the pointer: "image ...: WxH" new maximum logged; above the limit -> "too large: software cursor" (expected)
6. no flip regressions (flips counters rising, refused 0), no underrun / flip_done timeouts in the log
Risks: cursor plane DDB/watermark underrun; vblank evasion in the legacy cursor fast path; position math for rot 90/180
untested (X2 uses 270).

## Off / rollback
- off without reinstall: sudo nvram -d meowxe3-hwcursor (or =0); reboot -> software cursor.
- full rollback: bash ~/sbtest/gpurot/rollback.sh ~/meowxe3-backups/pre-hwcursor-<ts>; reboot (restores 1.0.25 + Accel 1.0.23 and rebuilds the 5-kext AuxKC).

# MeowXE3 1.0.27: hardware cursor — no software fallback for the enlarged (shake) pointer

On top of 1.0.26 (patches/meowxe3-1.0.26-hwcursor). Only xkpi/xnu/nmx_fb.cpp changes (p127.py, diff here).
User report: with 1.0.26 trails remained only while the pointer was enlarged (shake-to-locate); slow movement never trails.

## Cause
1.0.26 advertised a mode-dependent descriptor: 256x256 at the discovery call (login mode, 1:1), 384 at HiDPI. IOGraphics
records the descriptor once (IOFBCursorInfo showed 256x256) and refuses larger images before or in convertCursorImage;
that refusal path returned Unsupported without counting or logging -> WindowServer draws the enlarged pointer in software
-> the old software-cursor trails.

## Changes
- constant descriptor 1024x1024 32 bpp for every mode (IOFBCursorInfo becomes 1024x1024).
- any image whose panel size exceeds 256 is shrunk to fit 256x256 (aspect kept, box filter, hotspot scaled with it);
  position scale (mode->panel) unchanged.
- discovery call (null image) counted, never hides the plane.
- every remaining fallback counted + logged ("hwcursor: FALLBACK to software cursor (<reason>)", first 32):
  convertCursorImage refused (format / >1024), bad size, stage failed.
- MeowXE3HWCursor ioreg adds: discovery, fallbacks (= declined), convert-fails, shrunk, fallback-why/-w/-h,
  descriptor (1024), version (1027). Published from the worker thread only.

## Fallback-to-software paths (audit)
Fixed: (1) image larger than the mode-dependent limit (384 HiDPI / 256 native / 320 at 3200x2000 etc.) - now shrink;
(2) descriptor recorded at the login mode (256) applied to later modes - now constant 1024; (3) silent refusal - now counted.
Remaining (counted): (a) image > 1024x1024 or non-32bpp (never seen; WS max seen 192x384);
(b) zero-size image; (c) stage failure (unreachable after shrink).
By design: NVRAM switch off; allocation failure at boot (logged); external display head has no hw cursor (pointer on an
external monitor = software); WindowServer's own choices (e.g. screen recording with cursor capture, custom pointer
colours) are outside the driver.
Not fallbacks but "invisible plane" cases, counted in plane-*: dpms off (EAGAIN, re-applied at power-on), no panel crtc
(ENOENT, retried on the next move), update_plane errors (plane-fails/last-err).

## Artifacts
MeowXE3 sha256 c31c4337e093db3d85a82c8a1a435d10cca047adb7b54be9d2cc1ddb1b2b7a66 (NMXGPU e7e8c34f, 15531904 B)
MeowXE3-1.0.27-hwcursor.tgz 6696f7700cda653e0c002c4b9bec5e07905981de3a7f5ec73e887e6ee940a2f5 (MeowXE3.kext + install-127.sh)
Build: build-guest.sh rt (only nmx_fb.cpp changed), compile failures 0; _kmod_info present; imports identical to 1.0.26.

## Install / rollback
Installed 2026-12-15 02:13 TPE with stage-1.0.27/install-127.sh; backup ~/meowxe3-backups/pre-hwcursor127-20261214-101326
(1.0.26 + Accel 1.0.23 + AuxKC). AuxKC has all 5 (MeowXE3 1.0.27). Reboot pending.
Rollback to 1.0.26: bash ~/sbtest/gpurot/rollback.sh ~/meowxe3-backups/pre-hwcursor127-20261214-101326 ; sudo -n shutdown -r now
Software cursor without reinstall: sudo nvram -d meowxe3-hwcursor ; reboot.

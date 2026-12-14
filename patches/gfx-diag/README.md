# gfx-diag (2026-12-14)

- gfxopt-0011-slowlog.diff + nvmtl_slow.h: NVMTL logs any allocation / surface import / library / pipeline call over 4 ms and any command-buffer wait over 20 ms ("NVMTL: slow:"; NVMTL_SLOW=0 or /var/db/nvmtl-slow-off disables). Deployed on the X2.
- hitch.sh: Finder fullscreen enter/exit; Dock invert-step gaps, panel frame gaps, fps bursts, NVMTL slow calls. Checks Finder is frontmost before each keystroke.
- cap.sh: 10-minute background capture (panel counter poll, WindowServer sample on Dock animations, filtered logs).
- trails.m: parks the cursor, zig-zags it, parks it again, and diffs the front gpurot companion (IOSurfaceLookup) to find stale cursor pixels.

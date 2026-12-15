# NVMTL 0024: GPU execution time in the g22 stats

- g22 thread name gains "E<avg> X<max>": GPU execution ms (timestamp end - start) of frame command buffers that write
  IOSurfaces, next to L/M (commit -> done). L - E = queue wait behind other GPU work + completion detection.
- Context (2026-12-15): during windowed YouTube WindowServer frame CBs take L 6-8.5 ms (max ~15) vs 2.3 ms at the login
  screen; render GT awake 42-57% at 30 fps with the clock pinned at the 1500 MHz floor (MeowXE3 meowxe3-gpu-minfreq
  default), RP0 2200. Paired experiment: NVRAM meowxe3-gpu-minfreq=2000 (applied at boot by the kext).
- Rollback: deploy42.sh NVMTLDriver.0023; sudo nvram meowxe3-gpu-minfreq=1500 (or -d) + reboot.

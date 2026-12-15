# NVMTL 0022: frame pacing stats + blocking GPU wait in browser GPU processes

- Stats: Chrome's GPU process is sandboxed (no nvmtl.log, no os_log after lockdown), so every 2 s a thread renames itself
  "nvg22 a/b/c/d/e/f L<avg> M<max>": commits of frame command buffers (IOSurface writers or presents) whose gap from the
  previous one was <4, 4-12, 12-25, 25-38, 38-50, >=50 ms; L/M = commit -> done ms. Read: sudo tools/g22 <pid>
  (proc_pidinfo thread names). Off: /var/db/nvmtl-g22-stats-off or /private/tmp/nvmtl-g22-stats-off.
- Wake: processes with --type=gpu-process use gsub-wake (one blocking fence wait + semaphore wake) instead of 1 ms
  fence-poll slices. Measured before: Chrome GPU process ~13.5k fstat/s (one per drm ioctl), 26% kernel CPU.
  Off: /var/db/nvmtl-g22-wake-off or /private/tmp/nvmtl-g22-wake-off (read at process start; relaunch Chrome).
- WindowServer unchanged except the stats thread.
- Rollback: deploy42.sh with NVMTLDriver.0021 (X2 ~/sbtest/cpuopt/NVMTLDriver.0021).

# gfx-ws-pool (gfx-opt 0012 + 0013), NVMTL build 0012

- 0012: WindowServer gets the image memory reuse pool back (gfx-opt 0005 had excluded it). It covers colour images only, and
  each reused block is zeroed on the GPU (vkCmdClearColorImage in the next submit's pre-submit prologue). So it reads like the kernel's
  zeroed fresh memory. Without the pool, every 2560x1600 texture was a fresh xe BO create plus zeroing (~5 ms) on WindowServer's main
  thread, and the fullscreen-enter snapshot/transition makes dozens of them.
  Off switch: /var/db/nvmtl-ws-pool-off (then 0005 behaviour).
- 0013a: a pool block is prewarmed on a utility thread at device init. The first newBuffer took 60 ms (450 ms at login).
  Off switch: /var/db/nvmtl-prewarm-off or NVMTL_PREWARM=0.
- 0013b: the persistent VkPipelineCache file applies to every app, not only ruid!=euid processes.
  Off switch: /var/db/nvmtl-pcache-apps-off.

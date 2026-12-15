# NVMTL gfx-opt 0021 (on 0020)
- Per-queue scheduled order: with 0020 a surface-writing command buffer reports scheduled only after its writes finish; a later command
  buffer on the same queue (the one a browser may call waitUntilScheduled on) used to report scheduled at submit, i.e. before the earlier
  one -> WindowServer could still read a half-drawn surface (remaining rare scroll flash candidate). Now it waits for its own completion.
  Not for command buffers waiting on an event (CPU-signal deadlock risk). Only in processes where 0020 is on (--type=gpu-process).
- os_log counters every 5 s: log show --last 5m --predicate 'eventMessage CONTAINS "nvmtl-g21"' -> surface CBs, deferred count,
  avg/max commit->scheduled ms, ordered-behind count, event-skipped count.
- Off: /var/db/nvmtl-g21-off. Rollback: ~/sbtest/deploy42.sh ~/sbtest/cpuopt/NVMTLDriver.0020 (or .0019).
Measured during windowed YouTube (before 0021): WS 42 fps, 12 ms CPU/frame, 39-50% CPU; Chrome GPU process 26% CPU, renderer 21%,
VTDecoderXPCService idle (software decode), GPU RC6 81% (busy ~19%). Nothing saturated -> fps loss is latency/vsync misses, not throughput.

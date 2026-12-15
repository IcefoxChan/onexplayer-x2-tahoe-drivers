# NVMTL 0023: QoS for NVMTL worker queues, live WindowServer blocking-wait switch

- nvmtl.execution (pump worker) and nvmtl.gpu-wait (blocking-wait helpers) were created with default QoS. In WindowServer
  (main threads realtime, pri 79) a GPU-done wake-up could wait behind other work: the likely reason gsub-wake lost fps
  there (83 -> 73-81). Both now use QOS_CLASS_USER_INTERACTIVE. Off: /var/db/nvmtl-g23-qos-off (process start).
- WindowServer blocking GPU wait switched live: touch /var/db/nvmtl-g23-ws-wake = on, rm = off (re-read once a second).
- g22 stats hook moved after nvmtl_surface_register_writes.
- Finding: during windowed YouTube Chrome's GPU process commits no IOSurface-writing command buffers (g22 0 frames):
  video frames reach WindowServer as CALayer IOSurface contents straight from the VT decoder, so 0020/0021 do not touch
  the video path.
- Rollback: deploy42.sh NVMTLDriver.0022 (or 0021) + WindowServer restart.

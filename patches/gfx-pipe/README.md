# gfx-pipe (MeowXE3Accel 1.0.21) + boot persistence

- debug.nmxfb_early_complete (default 0, the old ordered path): completes the WindowServer transaction before GPU publish + flip. Frames go to a one-slot mailbox drained by the ordered worker. Counters: nmxfb_early_frames/drops/skips.
  Measured: Mission Control burst fps about 78 (off) vs about 81 (on), within noise, so it stays off.
- LaunchDaemon com.meowxe3.gfx-sysctl applies /etc/meowxe3-gfx.conf at boot (ordered=1, gpu_rotate=1). It waits for each sysctl OID. NVRAM/OC are not touched.
- fps.sh: polls debug.nmxfb_panel_ordered every ~5 ms and reports animation bursts with fps.
- install.sh: Accel only, plus the 5-kext kmutil load -z, then reboot.

# MeowXE3 1.0.35: GPU waitboost + WindowServer high-priority queues

Built on 1.0.34 (fbpower). Apply with p135.py on the kw gpu-src tree (or this diff). AuxKC with all 5 kexts.

## Waitboost (modeled on i915/xe waitboost)
- drm_syncobj.c drm_syncobj_array_wait_timeout: when a client blocks (timeout != 0, not WAIT_AVAILABLE) on a syncobj
  whose fence is still unsignalled, call nmx_waitboost_get_hook(); after done_waiting call the put hook.
- nmx_xe_module.c: waiter count; 0->1 schedules nmx_wb_work at once (system_highpri_wq), which sets GuC SLPC min freq
  to RP0 (2200 on the B370); last put schedules release after meowxe3-waitboost-ms (default 40, 5..1000) ms, which
  sets min back to the floor (meowxe3-gpu-minfreq, default 1500). All GuC calls inside xe_pm_runtime_get/put, from the work item only.
- Armed in nmx_xe_apply_minfreq after the floor is set ("waitboost armed" in the kernel log).
- Switch: NVRAM meowxe3-waitboost=2 -> off (re-read about once a second, live; releases the boost). Delete the variable -> on.
  meowxe3-waitboost-ms -> hysteresis. No sysctl (MeowXE3 cannot register sysctls; they live in Accel).
- Counters (IORegistry, NMXGPU, every 500 ms): MeowXE3WaitBoostOn, MeowXE3WaitBoosts (raises), MeowXE3WaitBoostWaits
  (boosting waits), MeowXE3WaitBoostMs (time boosted), MeowXE3WaitBoostActive, MeowXE3WaitBoostErrors.
  `ioreg -rc NMXGPU -l -d1 | grep WaitBoost`
- nmx_kext.cpp: nmx_xnu_publish_u64() (setProperty on the NMXGPU service).

## WindowServer queue priority
- nmx_misc.c priv_check: PRIV_SCHED_SETPRIORITY allowed for uid 88 (_windowserver), so xe lets WindowServer create
  HIGH priority exec queues (xe checks CAP_SYS_NICE for priority > normal). Used by NVMTL gfx-opt 0025.

## Result on the X2 (2026-12-15)
- Boot, login, vth ok. waitboost on (floor 1500, boost 2200, 40 ms). With the desktop + Chrome after login: ~150 boosting
  waits/s, boosted ~95% of the time (122 raises in 176 s) - with a 40 ms hysteresis and a WindowServer that waits every
  frame it behaves almost like a 2200 floor while anything draws; GPU still in RC6 ~70%.
- Rollback: ~/sbtest/gpurot/rollback.sh ~/meowxe3-backups/pre-fbpm135-20261215-045031 (1.0.34) + reboot.

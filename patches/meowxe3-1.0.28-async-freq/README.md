# MeowXE3 1.0.28 + MeowXE3Accel 1.0.24: async page flips (default OFF) + GPU frequency sampler

Installed on X2 2026-12-14 12:19 PST (AuxKC with all 5 kexts). Backup / rollback: ~/meowxe3-backups/pre-async128-20261214-121929, ~/sbtest/gpurot/rollback.sh <dir>.

## Async flips (debug.nmxfb_async_flip, default 0)
Nonblocking atomic flip of the primary plane: wait for the previous commit's flip_done (100 ms timeout), then drm_atomic_nonblocking_commit;
direct_prev[] keeps the buffer on screen alive; errors fall back to a blocking commit, 3 errors in a row turn async off.
Counters: debug.nmxfb_async_{flips,fallbacks,waits,wait_us,submit_us,timeouts,wait_max_us,last_err,offs,state}.

Login screen, same boot, anim 1900x1180 12 layers: blocking 79.7-89.3 fps, 5-21% of frames >12.5 ms, flip 2.3-4.05 ms/frame;
async 92.2-92.5 fps, 1.1-1.3% >12.5 ms, flip 0.08-1.06 ms/frame. 18 layers: 84.8 -> 93.0 fps. Soak ~20k async flips: 0 fallbacks, 0 timeouts, refused 0.
Not yet tested together with the hardware cursor under real input, so it stays OFF. Turn on: sudo sysctl debug.nmxfb_async_flip=1
(persist: add debug.nmxfb_async_flip=1 to /etc/meowxe3-gfx.conf).

## GPU frequency / RC6 sampler
10 ms thread_call, no forcewake: actual freq (MTL_MIRROR_TARGET_WP1), GT_CORE_STATUS, RC6 counter. ~1 s windows.
sysctl debug.nmxgpu_freq (text) and debug.nmxgpu_{act_mhz,samples,awake_samples,busy_mhz,avg_mhz,max_mhz,rc6_permille,sample_ms}.
Sustained load ramps 1500 -> 2200 MHz (RP0) within ~1 s; idle login screen RC6 ~87%. Min freq forced 1500 (NVRAM meowxe3-gpu-minfreq).

## Display-engine rotation (goal 3): not possible
skl_universal_plane.c: display ver >= 13 supports only ROTATE_0 / ROTATE_180 (Xe3 = display 30). The 270-degree panel keeps the gpurot compute pass.

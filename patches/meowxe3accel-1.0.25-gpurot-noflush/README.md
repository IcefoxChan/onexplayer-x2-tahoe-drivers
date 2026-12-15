# MeowXE3Accel 1.0.25: gpurot companion flush only on first 2 flips
Base 1.0.24 (Mac /private/tmp/meow-build-gpurot/src-as), patched copy src-fl, build: build-accel.sh src-fl/kexts/NVRM out-fl (Info.plist 1.0.25).
nmxGpuRotFlip used to CLFLUSHOPT the whole 16 MB companion every frame. GPU writes reach memory at batch end; only CPU-dirtied lines (zero-fill at creation) matter, so each companion is flushed on its first 2 flips only.
Switches: debug.nmxaccel_gpurot_flush_always=1 (runtime) or boot-arg meowxe3-gpurot-flush=1 = old behaviour. debug.nmxaccel_gpurot_verify=N compares N unflushed frames via an uncached mapping (display view) vs cached, every 8th row -> gpurot_verified / verify_rows / verify_bad.
Result on X2 (2026-12-15 00:17 ET): 200 frames verified, 37440+ rows, 0 bad; refused 0 stale 0. Runtime A/B at login screen: flush_always=1 10-28 ms flush/frame and 21-42 fps; 0 -> no flush, ~70 fps, sys CPU 3.9-5.7% -> 1.7-2.1%.
Rollback: X2 ~/sbtest/gpurot/rollback.sh ~/meowxe3-backups/pre-gpurot-20261214-211511 then reboot.

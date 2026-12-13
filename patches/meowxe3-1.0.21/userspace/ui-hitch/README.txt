JOJ-41 UI-hitch patches (made against plugin-unified as of BASE.sha256; plugin-unified itself was NOT modified)

Apply from ~/sbfix/build/plugin-unified (after JOJ-40 is done, or onto its tree):
  patch -p1 < ../../ui-hitch-patches/0001-nvmtl-descriptor-pool-sizing.diff
  patch -p1 < ../../ui-hitch-patches/0002-nvmtl-shared-readonly-cache.diff
Both touch only plugin/nvmtl_vk.c (0001) and plugin/NVMTLLibraryLoad.m (0002). If JOJ-40 changed those files, check BASE.sha256
against sha256sum and re-roll the hunks (they are small and self-contained).

0001  descriptor pool: first pool 8192 sets (was 4096), later pools 16384 sets (was 4096 each). Env override NVMTL_DESC_POOL_SETS /
      NVMTL_DESC_POOL_GROW_SETS (1024..32768) - set NVMTL_DESC_POOL_SETS=4096 to get the old first-pool size back without a rebuild.
      Pool sizes (UBO/SSBO/sampled/sampler/storage-image) scale with the set count exactly as before. New log line prints how long
      vkCreateDescriptorPool took, so the 450-697 ms stall can be attributed (pool creation vs GPU wait) from nvmtl.log.
0002  shared read-only cache: on a miss in the process's own aircache/spvcache, read <plugin root>/nvmtl/{aircache,spvcache}/<same file name>
      (/Library/GPUBundles/nvmtl/... for the installed plugin; NVMTL_SHARED_CACHE=<dir> overrides, =0 disables). Never written by the plugin.
      Covers aircache (.ll), spv, fc1, refl1, lk1 and variant1 reads. Latches off if the sandbox denies file-read-data (no-report check).
      Deploy the data once (root): mkdir -p /Library/GPUBundles/nvmtl/{aircache,spvcache}; tar -xzkf warm.tgz -C /Library/GPUBundles/nvmtl
      (warm.tgz from nvmtl-prewarm.sh snapshot; see also X2 ~/nvmtl-seed/).
Checked: patch -p1 --dry-run applies cleanly; clang -fsyntax-only error set identical before/after (the box lacks the full build flags, so
this is parity only, not a full build or runtime test).


JOJ-42 (2026-12-13) 0003-joj42-desc-pool-1024-prefetch-vfref-memo.diff  (on top of plugin-unified = JOJ-40 + 0001 + 0002)
Build: 1.0.19-joj40-42-20261213, built on X2 ~/sbtest/build42 (xcrun clang ... NVMTLDevice.m, same flags as CI), deployed live via ~/sbtest/deploy42.sh
(atomic rename into MeowXE3/NVMTLDriver.bundle + /Library/GPUBundles/NVMTLDriver.bundle). Backup of 1.0.19-joj40-41: X2 ~/meowxe3-backups/nvmtl-pre-20261213-005018/
Rollback: ~/sbtest/deploy42.sh ~/meowxe3-backups/nvmtl-pre-20261213-005018/NVMTLDriver
- nvmtl_vk.c: first descriptor pool 1024 sets (was 8192), later pools double up to 4096, created on a background queue once half the
  real capacity (ANV holds only ~3/16 of maxSets with this layout) is live; commit path adopts the prefetched pool. Env min now 256.
- NVMTLLibraryLoad.m: memo (memory + VFR1 marker file) for entries that reference visible functions, skipping fc prune + failed translate.
Data: shared read-only spvcache/aircache under MeowXE3/nvmtl seeded from isa (user+root), WindowServer and user caches (1049 -> 2128 spv).

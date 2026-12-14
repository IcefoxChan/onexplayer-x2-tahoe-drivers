# gfx-opt 0017: render twins (NVMTL) - STAGED, default OFF

Finding (X2, Arc B370): Xe3 fills a LINEAR colour attachment about 8x slower than an optimal-tiled one, whatever the memory type
(tools/gpu-bench/vkb.c VKB_MODE 0-4 at 2048x2048: optimal 57.8 Gpix/s; linear in device / host-coherent / host-cached / host-pointer memory 6.7-7.2).
On Intel, NVMTL makes every IOSurface texture a linear image over the surface's own pages, so every IOSurface render target is drawn linear
(mtlb.m: IOSurface 7.1 vs private 55 Gpix/s).

0017: a render pass on such a surface draws into an optimal-tiled scratch image (per surface, LRU of 6, retained by each command buffer),
copied in when the pass loads, copied back at endEncoding (only the scissor box when the pass loads and set scissors). WindowServer (or
NVMTL_RT_TWIN_KEEP=1) skips the copy-in while the twin still matches (IOSurface seed + per-process write generation).
Switch: /var/db/nvmtl-rt-twin or NVMTL_RT_TWIN=1 (0 off); NVMTL_RT_TWIN_MIN pixels (default 512x512).

Results: rtcheck.m correctness identical in all modes (load/clear/clear-only/blend/scissor/CPU write between passes).
2560x1600 IOSurface: 12 blended full layers 9.5 -> 3.8 ms; 1 full layer about equal; tiny unscissored draw 0.9 -> 1.7 ms.
WindowServer with it ON (login screen, anim 12 layers): 86-103 -> 54 fps - WS draws one unscissored, low-overdraw pass per frame,
so the full copy back costs more than it saves. Therefore OFF. Deployed binary = 0016+venc (hwenc registration in nvmtl_intel_hwdec.inc.m kept) + 0017,
built from X2 ~/sbtest/rttwin/plugin; rollback: ~/sbtest/deploy42.sh ~/sbtest/venc/NVMTLDriver.0016venc.
Next ideas: let the nvrot compute pass read WS's twin directly and copy back only for CPU/screenshot readers; per-app opt-in for heavy-overdraw apps.

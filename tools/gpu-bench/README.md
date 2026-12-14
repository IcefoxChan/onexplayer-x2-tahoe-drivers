# GPU micro-benchmarks (X2, Arc B370 10 Xe3 cores, RP0 2200 MHz, LPDDR5X-8533)

vkb.c: raw Vulkan straight on Mesa ANV (dlopen /Library/GPUBundles/nvmtl/libvulkan_intel.dylib, vk_icdGetInstanceProcAddr), SPIR-V in spv.h (glslangValidator).
mtlb.m: the same through Metal (NVMTL). rtcheck.m: IOSurface render-pass correctness/cost.

| test | ANV direct | Metal/NVMTL | note |
|---|---|---|---|
| FP32 FMA (8 vec4 chains) | 5.51 TFLOPS | 5.50 TFLOPS | peak 1280 lanes x 2 x 2.2 GHz = 5.63 -> 98% |
| DRAM shader read 256 MB | 112-113 GB/s | - | 136.5 GB/s theoretical -> 82% |
| shader copy 256 MB (r+w) | 108.5 GB/s | 100.5 GB/s | |
| L2-resident read (4 MB) | ~950 GB/s | - | |
| fill RGBA8 1024^2 (L2) | 56-58 Gpix/s | 55 Gpix/s | private textures |
| fill RGBA8 4096^2 (DRAM) | 27-28 Gpix/s | 27 Gpix/s | |
| fill into IOSurface (linear) | 6.7-7.2 Gpix/s | 7.1 Gpix/s | see gfx-opt 0017 |
| tiny command buffer round trip | 0.43 ms | 0.24-0.56 ms | |

Power (powermetrics): GPU FMA alone ~15.4 W package at 2200 MHz, no throttling; CPU 14 threads + GPU: 50-55 W package (PL2) and GPU still at 2200 in a 20 s test.

## 2026-12-14 follow-up (tiled IOSurface question)
- samp.m: sampling a linear IOSurface costs the same as a tiled texture (12 full layers 2560x1600: 5.99 vs 6.09 ms) - only RENDERING into linear is slow.
- Linear-RT penalty is independent of pitch (2000/2056/1536 wide: tiled 51-58 vs linear 7.1-7.3 Gpix/s) and of MOCS (isl picks the same MOCS for linear and tiled).
- Login screen, 12-layer anim at ~90 fps: GPU awake only 7.5% (RC6 90%), WindowServer main thread idle ~70% -> WindowServer is not GPU-bound; tiling its IOSurfaces would not raise its frame rate.
- stall.c: the 1 Hz ~235 ms hitch at the login screen (also with no anim running). During each gap only ~1 frame of kernel work happens (ord wait ~2.5 ms, flip ~8 ms) and WindowServer's main thread sits in its idle mach_msg receive: WindowServer simply does not render. Not the freq sampler (sample_ms=0), not settle (settle_ms=0), not ordered-wait timeouts.

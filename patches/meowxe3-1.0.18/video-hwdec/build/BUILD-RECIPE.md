Mesa: bffd91947efc + meowxe3 patches/base/mesa-macos-d96eaca.patch + ericek111 mesa 0001-0008 (vibe-nullmoth-xe3-qemu 7246d38)
      + patches/mesa/0009 + patches/0012 (this kit); configure = tools/build/build-mesa.sh "configure" with -Dvideo-codecs=all;
      toolchain: conda-forge (micromamba) llvmdev/clangdev/libclc/libllvmspirv 21.1.8, meson, ninja, bison; libdrm b97cbde + NullMoth + ericek 0001-0005.
      ninja src/intel/vulkan/libvulkan_intel.dylib; install_name_tool -id /Library/GPUBundles/nvmtl/libvulkan_intel.dylib,
      -change @rpath/libdrm.2.dylib /Library/GPUBundles/nvmtl/libdrm.2.dylib, -delete_rpath (both build rpaths), codesign -fs -.
FFmpeg 9.0.2 + yusufklncc ffmpeg/apply-patches.sh (10 patches), configure-shared.sh -> libavcodec.63/libavutil.61 (LGPL-2.1+).
Decoder: yusufklncc videotoolbox/build.sh (intelxeav1.c + vtdirect*.c) -> libintelxeav1dec.dylib (0 warnings).
Plugin: 1.0.17 unified NVMTLDevice.m + #include "nvmtl_intel_hwdec.inc.m" (same clang flags as userspace/build.sh; 0 new warnings).

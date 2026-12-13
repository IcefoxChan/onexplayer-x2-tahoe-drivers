#!/bin/bash
R=/private/tmp/meow-video-build
export PATH=$R/tc/bin:/usr/bin:/bin:/usr/sbin:/sbin
export PKG_CONFIG_PATH=$R/sysroot/lib/pkgconfig:$R/tc/lib/pkgconfig
ninja -C $R/mesa-build -j10 src/intel/vulkan/libvulkan_intel.dylib && echo MESA-NINJA-DONE

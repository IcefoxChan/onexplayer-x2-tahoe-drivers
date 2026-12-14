#!/bin/bash
set -x
R=$HOME/venc-build; cd $R
exec > >(tee -a $R/build2.log) 2>&1
date
export PATH=$R/tc/bin:/usr/bin:/bin:/usr/sbin:/sbin
export CC="xcrun clang" CXX="xcrun clang++" OBJC="xcrun clang"
export CFLAGS="-arch x86_64 -mmacosx-version-min=15.0" CXXFLAGS="-arch x86_64 -mmacosx-version-min=15.0"
export LDFLAGS="-arch x86_64 -mmacosx-version-min=15.0 -Wl,-rpath,$R/tc/lib"
if [ ! -f $R/sysroot/lib/libdrm.2.dylib ]; then
  rm -rf libdrm/build
  meson setup libdrm/build libdrm --prefix=$R/sysroot --buildtype=release -Dintel=disabled -Damdgpu=disabled -Dradeon=disabled \
    -Dnouveau=disabled -Dvmwgfx=disabled -Dtests=false -Dman-pages=disabled -Dvalgrind=disabled -Dcairo-tests=disabled || exit 10
  ninja -C libdrm/build install || exit 11
fi
export PKG_CONFIG_PATH=$R/sysroot/lib/pkgconfig:$R/tc/lib/pkgconfig
B=$R/mesa-build
if [ ! -f $B/build.ninja ]; then
  meson setup "$B" mesa --buildtype=release --prefix=/Library/GPUBundles/nvmtl \
    -Dvulkan-drivers=intel -Dgallium-drivers= -Dplatforms= -Dglx=disabled -Degl=disabled -Dgles1=disabled \
    -Dgles2=disabled -Dopengl=false -Dllvm=enabled -Dshared-llvm=enabled -Dintel-rt=disabled -Dintel-elk=false \
    -Dvideo-codecs=all -Dvalgrind=disabled -Dlibunwind=disabled -Dbuild-tests=false -Dtools= -Dzstd=disabled \
    -Dmesa-clc=auto -Dprecomp-compiler=auto || exit 12
fi
ninja -C "$B" -j16 src/intel/vulkan/libvulkan_intel.dylib || exit 13
echo MESA-BUILD-OK
date

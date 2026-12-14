#!/bin/bash
# venc ANV build: Mesa bffd91947ef + nvidia-macos-driver mesa-macos patch + ericek mesa 0001-0011 (+0009 Xe3 encode gate) + MeowXE3 mesa/0009
set -x
R=$HOME/venc-build
mkdir -p $R && cd $R
exec > >(tee -a $R/build.log) 2>&1
date
# toolchain
if [ ! -x $R/mm/bin/micromamba ]; then
  mkdir -p mm && curl -Ls https://micro.mamba.pm/api/micromamba/osx-64/latest | tar -xj -C mm bin/micromamba || exit 1
fi
export MAMBA_ROOT_PREFIX=$R/mmroot
if [ ! -x $R/tc/bin/meson ]; then
  $R/mm/bin/micromamba create -y -p $R/tc -c conda-forge python=3.12 meson ninja bison flex pkg-config mako pyyaml packaging \
    llvmdev=21.1.8 clangdev=21.1.8 libclc libllvmspirv zlib ply || exit 2
fi
export PATH=$R/tc/bin:/usr/bin:/bin:/usr/sbin:/sbin
# sources
[ -d libdrm ] || git clone -q https://gitlab.freedesktop.org/mesa/drm.git libdrm || exit 3
[ -d mesa ] || git clone -q --filter=blob:none https://gitlab.freedesktop.org/mesa/mesa.git mesa || exit 4
git config --global user.email venc@x2 ; git config --global user.name venc
if [ ! -f libdrm/.venc-patched ]; then
  (cd libdrm && git checkout -q b97cbde15c5c && git apply $R/p/libdrm-macos-d96eaca.patch && git commit -qam base && git am -q $R/p/libdrm/*.patch && touch .venc-patched) || exit 5
fi
if [ ! -f mesa/.venc-patched ]; then
  (cd mesa && git checkout -q bffd91947ef && git apply $R/p/mesa-macos-d96eaca.patch && git commit -qam base && git am -q $R/p/mesa/*.patch && touch .venc-patched) || exit 6
fi
echo SOURCES-OK

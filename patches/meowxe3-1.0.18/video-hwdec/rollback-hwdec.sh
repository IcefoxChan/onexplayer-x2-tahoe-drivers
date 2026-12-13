#!/bin/bash
# rollback-hwdec.sh [backup-dir] - restore the plugin binary + ANV saved by install-hwdec.sh, remove the codec libraries. Needs sudo.
set -eo pipefail
G=/Library/GPUBundles; [ "$(id -u)" = 0 ] || { echo "run with sudo"; exit 1; }
B=$1; [ -n "$B" ] || B=$(cat $G/.meow-hwdec-last-backup); [ -f $B/NVMTLDriver ] || { echo "no backup at $B"; exit 1; }
install -m 755 -o root -g wheel $B/libvulkan_intel.dylib $G/nvmtl/libvulkan_intel.dylib
install -m 755 -o root -g wheel $B/NVMTLDriver $G/NVMTLDriver.bundle/Contents/MacOS/NVMTLDriver
if [ -d $B/_CodeSignature ]; then rm -rf $G/NVMTLDriver.bundle/Contents/_CodeSignature; cp -R $B/_CodeSignature $G/NVMTLDriver.bundle/Contents/; fi
rm -f $G/nvmtl/libintelxeav1dec.dylib $G/nvmtl/libavcodec.63.dylib $G/nvmtl/libavutil.61.dylib $G/nvmtl/no-hwdec
MX=/System/Library/CoreServices/CoreTypes.bundle/Contents/Library/MeowXE3
if [ -f $B/MeowXE3/NVMTLDriver ] && [ -d $MX ]; then install -m 755 -o root -g wheel $B/MeowXE3/libvulkan_intel.dylib $MX/nvmtl/libvulkan_intel.dylib
  install -m 755 -o root -g wheel $B/MeowXE3/NVMTLDriver $MX/NVMTLDriver.bundle/Contents/MacOS/NVMTLDriver; codesign -fs - $MX/NVMTLDriver.bundle
  rm -f $MX/nvmtl/libintelxeav1dec.dylib $MX/nvmtl/libavcodec.63.dylib $MX/nvmtl/libavutil.61.dylib; fi
codesign --verify --strict --deep $G/NVMTLDriver.bundle || codesign -fs - $G/NVMTLDriver.bundle
echo "ROLLED BACK from $B - log out/in or reboot"

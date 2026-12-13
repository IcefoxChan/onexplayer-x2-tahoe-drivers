#!/bin/bash
# install-hwdec.sh - MeowXE3 1.0.17 + Intel hardware video decode (H.264/HEVC/AV1/VP9 via Vulkan Video -> VideoToolbox)
# Run ON TOP of an installed 1.0.17 unified package. Needs sudo. NOT run by the build agent.
#   sudo bash install-hwdec.sh            # standard /Library/GPUBundles install
#   sudo bash install-hwdec.sh --meowxe3  # also update the relocated Safari Option A copy (needs writable system volume)
# Takes effect for apps started afterwards; log out/in (or reboot) so WindowServer/Dock pick up the new plugin binary.
set -eo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); G=/Library/GPUBundles; TS=$(date +%Y%m%d-%H%M%S); B=$G/.meow-hwdec-backup-$TS
[ "$(id -u)" = 0 ] || { echo "run with sudo"; exit 1; }
[ -d $G/NVMTLDriver.bundle ] && [ -f $G/nvmtl/libvulkan_intel.dylib ] || { echo "1.0.17 not installed in $G"; exit 1; }
mkdir -p $B; cp -p $G/nvmtl/libvulkan_intel.dylib $B/; cp -p $G/NVMTLDriver.bundle/Contents/MacOS/NVMTLDriver $B/
cp -Rp $G/NVMTLDriver.bundle/Contents/_CodeSignature $B/ 2>/dev/null || true; echo "$B" > $G/.meow-hwdec-last-backup
for f in libvulkan_intel.dylib libintelxeav1dec.dylib libavcodec.63.dylib libavutil.61.dylib; do
  install -m 755 -o root -g wheel "$HERE/GPUBundles/nvmtl/$f" "$G/nvmtl/$f"; codesign --verify --strict "$G/nvmtl/$f"; done
install -m 755 -o root -g wheel "$HERE/GPUBundles/NVMTLDriver.bundle/Contents/MacOS/NVMTLDriver" $G/NVMTLDriver.bundle/Contents/MacOS/NVMTLDriver
rm -rf $G/NVMTLDriver.bundle/Contents/_CodeSignature; cp -R "$HERE/GPUBundles/NVMTLDriver.bundle/Contents/_CodeSignature" $G/NVMTLDriver.bundle/Contents/
chown -R root:wheel $G/NVMTLDriver.bundle; codesign --verify --strict --deep $G/NVMTLDriver.bundle && echo "plugin OK"
if [ "$1" = --meowxe3 ]; then
  MX=/System/Library/CoreServices/CoreTypes.bundle/Contents/Library/MeowXE3
  [ -d $MX ] || { echo "no $MX (Option A not installed) - skipped"; exit 0; }
  mkdir -p $B/MeowXE3; cp -p $MX/nvmtl/libvulkan_intel.dylib $B/MeowXE3/; cp -p $MX/NVMTLDriver.bundle/Contents/MacOS/NVMTLDriver $B/MeowXE3/
  for f in libvulkan_intel.dylib libintelxeav1dec.dylib libavcodec.63.dylib libavutil.61.dylib; do install -m 755 -o root -g wheel "$HERE/MeowXE3/nvmtl/$f" $MX/nvmtl/$f; done
  ditto "$HERE/MeowXE3/NVMTLDriver.bundle" $MX/NVMTLDriver.bundle; chown -R root:wheel $MX; codesign --verify --strict --deep $MX/NVMTLDriver.bundle && echo "MeowXE3 copy OK"
fi
echo "INSTALLED (backup: $B). Kill switches: NVMTL_NO_HWDEC=1 | sudo touch $G/nvmtl/no-hwdec | NVMTL_NO_HWDEC_AVC=1 | ANV_NO_VIDEO=1"

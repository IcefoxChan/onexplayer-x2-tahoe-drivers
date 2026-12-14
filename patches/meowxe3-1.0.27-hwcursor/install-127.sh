#!/bin/bash
# install-127.sh: MeowXE3 1.0.27 (hardware cursor: constant 1024 descriptor, shrink-to-fit, fallback counters). Run on the X2 from this stage dir.
# Replaces only MeowXE3.kext; backs up both MeowXE3 kexts and the AuxKC; rebuilds the AuxKC with all 5 kexts. Needs a reboot.
# Does not touch OC_EFI, NVRAM or NVMTL (keeps meowxe3-hwcursor as set).
set -euo pipefail
ST=$(cd "$(dirname "$0")" && pwd)
TS=$(date +%Y%m%d-%H%M%S); BK=$HOME/meowxe3-backups/pre-hwcursor127-$TS; mkdir -p "$BK"
codesign --verify --strict "$ST/MeowXE3.kext"
[ "$(shasum -a 256 "$ST/MeowXE3.kext/Contents/MacOS/MeowXE3" | cut -d' ' -f1)" = c31c4337e093db3d85a82c8a1a435d10cca047adb7b54be9d2cc1ddb1b2b7a66 ] || { echo "sha mismatch"; exit 1; }
sudo -n ditto /Library/Extensions/MeowXE3.kext "$BK/MeowXE3.kext"
sudo -n ditto /Library/Extensions/MeowXE3Accel.kext "$BK/MeowXE3Accel.kext"
sudo -n cp -p /Library/KernelCollections/AuxiliaryKernelExtensions.kc "$BK/"
echo "backup: $BK"
sudo -n rm -rf /Library/Extensions/.MeowXE3.kext.new
sudo -n ditto "$ST/MeowXE3.kext" /Library/Extensions/.MeowXE3.kext.new
sudo -n chown -R root:wheel /Library/Extensions/.MeowXE3.kext.new; sudo -n chmod -R 755 /Library/Extensions/.MeowXE3.kext.new
codesign --verify --strict /Library/Extensions/.MeowXE3.kext.new
sudo -n rm -rf /Library/Extensions/MeowXE3.kext; sudo -n mv /Library/Extensions/.MeowXE3.kext.new /Library/Extensions/MeowXE3.kext
echo "MeowXE3 $(/usr/libexec/PlistBuddy -c 'Print :CFBundleVersion' /Library/Extensions/MeowXE3.kext/Contents/Info.plist) $(shasum -a 256 /Library/Extensions/MeowXE3.kext/Contents/MacOS/MeowXE3 | cut -c1-16)"
set +e
sudo -n kmutil load -z -p /Library/Extensions/MeowXE3.kext -p /Library/Extensions/MeowXE3Accel.kext -p /Library/Extensions/MeowXE3AGDC.kext -p "/Library/Application Support/IntelPCIeBT/kext/IntelPCIeBluetoothTransport.kext" -p /Library/Extensions/MeowNPU.kext; rc=$?
set -e
echo "kmutil rc=$rc (28 = rebuilt, needs reboot)"
kmutil inspect -a x86_64 -A /Library/KernelCollections/AuxiliaryKernelExtensions.kc 2>/dev/null | grep -E 'com\.meowxe3\.MeowXE3( |\.Accel )'
echo "INSTALL_OK $BK -- reboot to load"


#!/bin/bash
# gfx-gpurot deep fix #1 install (MeowXE3 1.0.23 + MeowXE3Accel 1.0.19). Run on the X2 from the unpacked stage dir.
# Copies both kexts to /Library/Extensions and rebuilds the AuxKC with kmutil load -z (all 5 AuxKC kexts, or the others drop out of it). Needs a reboot. Does not touch
# OC_EFI, NVRAM or NVMTL. The GPU path stays OFF until you turn it on (see README "Turn on").
set -euo pipefail
ST=$(cd "$(dirname "$0")" && pwd)
TS=$(date +%Y%m%d-%H%M%S); BK=$HOME/meowxe3-backups/pre-gpurot-$TS; mkdir -p "$BK"
for k in MeowXE3 MeowXE3Accel; do codesign --verify --strict "$ST/$k.kext"; done
sudo -n ditto /Library/Extensions/MeowXE3.kext "$BK/MeowXE3.kext"
sudo -n ditto /Library/Extensions/MeowXE3Accel.kext "$BK/MeowXE3Accel.kext"
sudo -n cp -p /Library/KernelCollections/AuxiliaryKernelExtensions.kc "$BK/"
echo "backup: $BK"
for k in MeowXE3 MeowXE3Accel; do
  sudo -n rm -rf /Library/Extensions/.$k.kext.new
  sudo -n ditto "$ST/$k.kext" /Library/Extensions/.$k.kext.new
  sudo -n chown -R root:wheel /Library/Extensions/.$k.kext.new; sudo -n chmod -R 755 /Library/Extensions/.$k.kext.new
  codesign --verify --strict /Library/Extensions/.$k.kext.new
  sudo -n rm -rf /Library/Extensions/$k.kext; sudo -n mv /Library/Extensions/.$k.kext.new /Library/Extensions/$k.kext
  echo "$k $(/usr/libexec/PlistBuddy -c 'Print :CFBundleVersion' /Library/Extensions/$k.kext/Contents/Info.plist) $(dwarfdump --uuid /Library/Extensions/$k.kext/Contents/MacOS/$k | cut -d' ' -f2)"
done
set +e
sudo -n kmutil load -z -p /Library/Extensions/MeowXE3.kext -p /Library/Extensions/MeowXE3Accel.kext -p /Library/Extensions/MeowXE3AGDC.kext -p "/Library/Application Support/IntelPCIeBT/kext/IntelPCIeBluetoothTransport.kext" -p /Library/Extensions/MeowNPU.kext; rc=$?
set -e
echo "kmutil rc=$rc (28 = rebuilt, needs reboot)"
kmutil inspect -a x86_64 -A /Library/KernelCollections/AuxiliaryKernelExtensions.kc 2>/dev/null | grep -E 'com\.meowxe3\.MeowXE3( |\.Accel )'
echo "INSTALL_OK $BK -- reboot to load"

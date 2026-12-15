#!/bin/bash
# install-139.sh: MeowXE3 1.0.39 (1.0.38 + 100 Hz second panel mode + vbl-phase fix) and X2CpuPM 0.1 (new, 6th AuxKC kext).
# MeowXE3Accel stays 1.0.26. Run on the X2 from this stage dir holding ~/sbtest/x2-reboot.lock. Backs up the kexts and the
# AuxKC; rebuilds the AuxKC with all 6 kexts. Needs a reboot. Does not touch OC_EFI, NVRAM, NVMTL, loginwindow or WS prefs.
set -euo pipefail
ST=$(cd "$(dirname "$0")" && pwd)
TS=$(date +%Y%m%d-%H%M%S); BK=$HOME/meowxe3-backups/pre-hz139-$TS; mkdir -p "$BK"
for k in MeowXE3 X2CpuPM; do codesign --verify --strict "$ST/$k.kext"; done
sudo -n ditto /Library/Extensions/MeowXE3.kext "$BK/MeowXE3.kext"
sudo -n ditto /Library/Extensions/MeowXE3Accel.kext "$BK/MeowXE3Accel.kext"
sudo -n cp -p /Library/KernelCollections/AuxiliaryKernelExtensions.kc "$BK/"
echo "backup: $BK"
for k in MeowXE3 X2CpuPM; do
  sudo -n rm -rf /Library/Extensions/.$k.kext.new
  sudo -n ditto "$ST/$k.kext" /Library/Extensions/.$k.kext.new
  sudo -n chown -R root:wheel /Library/Extensions/.$k.kext.new; sudo -n chmod -R 755 /Library/Extensions/.$k.kext.new
  codesign --verify --strict /Library/Extensions/.$k.kext.new
  sudo -n rm -rf /Library/Extensions/$k.kext; sudo -n mv /Library/Extensions/.$k.kext.new /Library/Extensions/$k.kext
  echo "$k $(/usr/libexec/PlistBuddy -c 'Print :CFBundleVersion' /Library/Extensions/$k.kext/Contents/Info.plist) $(shasum -a 256 /Library/Extensions/$k.kext/Contents/MacOS/$k | cut -c1-16)"
done
set +e
sudo -n kmutil load -z -p /Library/Extensions/MeowXE3.kext -p /Library/Extensions/MeowXE3Accel.kext -p /Library/Extensions/MeowXE3AGDC.kext -p "/Library/Application Support/IntelPCIeBT/kext/IntelPCIeBluetoothTransport.kext" -p /Library/Extensions/MeowNPU.kext -p /Library/Extensions/X2CpuPM.kext; rc=$?
set -e
echo "kmutil rc=$rc (28 = rebuilt, needs reboot)"
kmutil inspect -a x86_64 -A /Library/KernelCollections/AuxiliaryKernelExtensions.kc 2>/dev/null | grep -E 'com\.meowxe3|IntelPCIe|X2CpuPM'
[ $rc = 28 ] || [ $rc = 0 ] || { echo "KMUTIL FAILED rc=$rc - restore with ~/sbtest/gpurot/rollback.sh $BK"; exit 3; }
echo "INSTALL_OK $BK -- reboot to load"


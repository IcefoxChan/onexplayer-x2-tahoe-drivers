#!/bin/bash
# install-136.sh: MeowXE3 1.0.35 (1.0.34 + GPU waitboost: min freq raised to RP0 while a client waits on an unsignalled syncobj, released after meowxe3-waitboost-ms (40); meowxe3-waitboost=2 off; + _windowserver (uid 88) allowed high-priority exec queues). MeowXE3Accel stays as installed (1.0.24).
# + MeowXE3Accel 1.0.24 (debug.nmxfb_async_* / debug.nmxgpu_* sysctls). Run on the X2 from this stage dir, holding
# ~/sbtest/x2-reboot.lock. Backs up both MeowXE3 kexts and the AuxKC; rebuilds the AuxKC with all 5 kexts (the other three
# as installed now). Needs a reboot. Does not touch OC_EFI, NVRAM, NVMTL, loginwindow or WindowServer prefs.
set -euo pipefail
ST=$(cd "$(dirname "$0")" && pwd)
TS=$(date +%Y%m%d-%H%M%S); BK=$HOME/meowxe3-backups/pre-fbpm136-$TS; mkdir -p "$BK"
for k in MeowXE3; do codesign --verify --strict "$ST/$k.kext"; done
sudo -n ditto /Library/Extensions/MeowXE3.kext "$BK/MeowXE3.kext"
sudo -n ditto /Library/Extensions/MeowXE3Accel.kext "$BK/MeowXE3Accel.kext"
sudo -n cp -p /Library/KernelCollections/AuxiliaryKernelExtensions.kc "$BK/"
echo "backup: $BK"
for k in MeowXE3; do
  sudo -n rm -rf /Library/Extensions/.$k.kext.new
  sudo -n ditto "$ST/$k.kext" /Library/Extensions/.$k.kext.new
  sudo -n chown -R root:wheel /Library/Extensions/.$k.kext.new; sudo -n chmod -R 755 /Library/Extensions/.$k.kext.new
  codesign --verify --strict /Library/Extensions/.$k.kext.new
  sudo -n rm -rf /Library/Extensions/$k.kext; sudo -n mv /Library/Extensions/.$k.kext.new /Library/Extensions/$k.kext
  echo "$k $(/usr/libexec/PlistBuddy -c 'Print :CFBundleVersion' /Library/Extensions/$k.kext/Contents/Info.plist) $(shasum -a 256 /Library/Extensions/$k.kext/Contents/MacOS/$k | cut -c1-16)"
done
for k in /Library/Extensions/MeowXE3AGDC.kext "/Library/Application Support/IntelPCIeBT/kext/IntelPCIeBluetoothTransport.kext" /Library/Extensions/MeowNPU.kext; do
  echo "as installed: $(basename "$k") $(/usr/libexec/PlistBuddy -c 'Print :CFBundleVersion' "$k/Contents/Info.plist")"; done
set +e
sudo -n kmutil load -z -p /Library/Extensions/MeowXE3.kext -p /Library/Extensions/MeowXE3Accel.kext -p /Library/Extensions/MeowXE3AGDC.kext -p "/Library/Application Support/IntelPCIeBT/kext/IntelPCIeBluetoothTransport.kext" -p /Library/Extensions/MeowNPU.kext; rc=$?
set -e
echo "kmutil rc=$rc (28 = rebuilt, needs reboot)"
kmutil inspect -a x86_64 -A /Library/KernelCollections/AuxiliaryKernelExtensions.kc 2>/dev/null | grep -E 'com\.meowxe3|IntelPCIe'
[ $rc = 28 ] || [ $rc = 0 ] || { echo "KMUTIL FAILED rc=$rc - restore with ~/sbtest/gpurot/rollback.sh $BK"; exit 3; }
echo "INSTALL_OK $BK -- reboot to load"

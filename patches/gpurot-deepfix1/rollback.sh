#!/bin/bash
# rollback.sh <backup dir from install.sh>: put MeowXE3 1.0.21 + MeowXE3Accel 1.0.18 back and rebuild the AuxKC; then reboot.
set -euo pipefail
BK="$1"; [ -n "$BK" ] || { echo "usage: rollback.sh <backup dir>"; exit 1; }
for k in MeowXE3 MeowXE3Accel; do
  codesign --verify --strict "$BK/$k.kext"
  sudo -n rm -rf /Library/Extensions/$k.kext; sudo -n ditto "$BK/$k.kext" /Library/Extensions/$k.kext
  sudo -n chown -R root:wheel /Library/Extensions/$k.kext
done
sudo -n kmutil load -z -p /Library/Extensions/MeowXE3.kext -p /Library/Extensions/MeowXE3Accel.kext -p /Library/Extensions/MeowXE3AGDC.kext -p "/Library/Application Support/IntelPCIeBT/kext/IntelPCIeBluetoothTransport.kext" -p /Library/Extensions/MeowNPU.kext || true
echo "ROLLBACK_OK -- reboot"

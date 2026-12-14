#!/bin/bash
set -euo pipefail
ST=$HOME/sbtest/gpurot/stage-1.0.21a; TS=$(date +%Y%m%d-%H%M%S); BK=$HOME/meowxe3-backups/pre-accel1021-$TS; mkdir -p $BK
sudo -n ditto /Library/Extensions/MeowXE3Accel.kext $BK/MeowXE3Accel.kext
codesign --verify --strict $ST/MeowXE3Accel.kext
sudo -n rm -rf /Library/Extensions/.MeowXE3Accel.kext.new; sudo -n ditto $ST/MeowXE3Accel.kext /Library/Extensions/.MeowXE3Accel.kext.new
sudo -n chown -R root:wheel /Library/Extensions/.MeowXE3Accel.kext.new; sudo -n chmod -R 755 /Library/Extensions/.MeowXE3Accel.kext.new
sudo -n rm -rf /Library/Extensions/MeowXE3Accel.kext; sudo -n mv /Library/Extensions/.MeowXE3Accel.kext.new /Library/Extensions/MeowXE3Accel.kext
codesign --verify --strict /Library/Extensions/MeowXE3Accel.kext
sudo -n mkdir -p /usr/local/libexec
sudo -n cp $ST/meowxe3-gfx-sysctl.sh /usr/local/libexec/; sudo -n chmod 755 /usr/local/libexec/meowxe3-gfx-sysctl.sh
[ -f /etc/meowxe3-gfx.conf ] || sudo -n cp $ST/meowxe3-gfx.conf /etc/meowxe3-gfx.conf
sudo -n cp $ST/com.meowxe3.gfx-sysctl.plist /Library/LaunchDaemons/; sudo -n chown root:wheel /Library/LaunchDaemons/com.meowxe3.gfx-sysctl.plist; sudo -n chmod 644 /Library/LaunchDaemons/com.meowxe3.gfx-sysctl.plist
plutil -lint /Library/LaunchDaemons/com.meowxe3.gfx-sysctl.plist
set +e
sudo -n kmutil load -z -p /Library/Extensions/MeowXE3.kext -p /Library/Extensions/MeowXE3Accel.kext -p /Library/Extensions/MeowXE3AGDC.kext -p "/Library/Application Support/IntelPCIeBT/kext/IntelPCIeBluetoothTransport.kext" -p /Library/Extensions/MeowNPU.kext; echo "kmutil rc=$?"
set -e
kmutil inspect -a x86_64 -A /Library/KernelCollections/AuxiliaryKernelExtensions.kc 2>/dev/null | grep -E 'com\.meowxe3|IntelPCIe' | awk '{print $1,$2}'
echo "INSTALL_OK $BK"

#!/bin/bash
# rollback-unified-1.0.18.sh - restore the live files saved by install-unified-1.0.18.sh, rebuild the AuxKC
#   sudo ./rollback-unified-1.0.18.sh --yes [backup dir]     (default: the dir in /var/db/meowxe3-last-backup)
set -uo pipefail
[ "$(id -u)" = 0 ] || { echo "run with sudo"; exit 1; }
[ "${1:-}" = --yes ] || { echo "usage: sudo $0 --yes [backup dir]"; exit 0; }
BK=${2:-$(cat /var/db/meowxe3-last-backup 2>/dev/null)}
[ -f "$BK/live.tgz" ] || { echo "no backup at '$BK'"; exit 1; }
( cd "$BK" && shasum -a 256 -c SHA256SUMS ) || { echo "backup checksum mismatch"; exit 1; }
LE=/Library/Extensions; GB=/Library/GPUBundles
rm -rf "$LE/MeowXE3.kext" "$LE/MeowXE3Accel.kext" "$GB/NVMTLDriver.bundle" "$GB/nvmtl/fc-prune" "$GB/nvmtl/libintelxeav1dec.dylib" "$GB/nvmtl/libavcodec.63.dylib" "$GB/nvmtl/libavutil.61.dylib"
tar --no-xattrs -xzf "$BK/live.tgz" -C / 2>/dev/null || tar xzf "$BK/live.tgz" -C / || { echo "extract failed"; exit 1; }
for k in MeowXE3 MeowXE3Accel; do codesign --verify --strict "$LE/$k.kext" && echo "$k $(/usr/libexec/PlistBuddy -c 'Print :CFBundleVersion' $LE/$k.kext/Contents/Info.plist)"; done
BT="/Library/Application Support/IntelPCIeBT/kext/IntelPCIeBluetoothTransport.kext"
ARGS=( -p $LE/MeowXE3.kext -p $LE/MeowXE3Accel.kext -p $LE/MeowXE3AGDC.kext ); [ -d "$BT" ] && ARGS+=( -p "$BT" )
kmutil load -z "${ARGS[@]}"; echo "kmutil load rc=$? - wait until kmutil inspect -A /Library/KernelCollections/AuxiliaryKernelExtensions.kc shows the restored UUIDs, then reboot"


#!/bin/bash
# rollback-unified.sh - restore what install-unified.sh replaced, from the newest backup-live-*/live.tgz
#   sudo ./rollback-unified.sh            show which backup would be restored
#   sudo ./rollback-unified.sh --yes      restore it (kexts, NVMTLDriver.bundle, libnvk_zink.dylib, display override,
#                                         CoreTypes MeowXE3 copy if it existed), then rebuild the AuxKC
# Without a backup (nothing was installed) there is nothing to roll back.
# Also removes the fc-prune flag and a CoreTypes MeowXE3 copy that did not exist before the install.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
[ "$(id -u)" = 0 ] || { echo "run with sudo"; exit 1; }
B=$(cat "$HERE/LAST-BACKUP" 2>/dev/null || ls -1d "$HERE"/backup-live-* 2>/dev/null | tail -1 || true)
{ [ -n "$B" ] && [ -f "$B/live.tgz" ]; } || { echo "no backup found - nothing to roll back"; exit 0; }
echo "backup: $B/live.tgz"; tar tzf "$B/live.tgz" | awk -F/ '{print "/"$1"/"$2"/"$3}' | sort -u
[ "${1:-}" = --yes ] || { echo "add --yes to restore"; exit 0; }
CT=/System/Library/CoreServices/CoreTypes.bundle/Contents/Library/MeowXE3
tar tzf "$B/live.tgz" | grep -q "CoreTypes.bundle/Contents/Library/MeowXE3" || rm -rf "$CT"
for p in Library/Extensions/MeowXE3.kext Library/Extensions/MeowXE3Accel.kext Library/GPUBundles/NVMTLDriver.bundle; do rm -rf "/$p"; done
tar xzpf "$B/live.tgz" -C /
rm -f /Library/GPUBundles/nvmtl/fc-prune
chown -R root:wheel /Library/Extensions/MeowXE3.kext /Library/Extensions/MeowXE3Accel.kext
kmutil install --update-all
echo "restored. log out/in (userspace) and reboot (kernel, display override)"

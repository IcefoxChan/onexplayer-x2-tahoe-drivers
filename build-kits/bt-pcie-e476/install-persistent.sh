#!/usr/bin/env bash
# install-persistent.sh — make the Intel PCIe Bluetooth (8086:E476) userspace stack survive reboots.
#
# Installs (idempotent; never reboots, never touches OpenCore EFI or any kext collection):
#   /Library/Application Support/IntelPCIeBT/firmware/*          official ibt-00a0-0291-* blobs
#   /Library/Application Support/IntelPCIeBT/kext/*.kext         reference copy of the kext (not scanned by kernelmanagerd)
#   /usr/local/libexec/btintel-vhcid                             ad-hoc signed + com.apple.developer.usb.host-controller-interface
#   /usr/local/bin/btintel-ctl                                   diagnostic CLI
#   /Library/LaunchDaemons/com.oxpx2.btintel-vhcid.plist         RunAtLoad + KeepAlive, log: /var/log/btintel-vhcid.log
#
# Kext loading is NOT handled here: IntelPCIeBluetoothTransport.kext must already be part of the
# approved AuxiliaryKernelExtensions.kc (created once by "test-bt-e476.sh b1"). The AuxKC persists across
# reboots and auto-matches 8086:E476 at boot; see ROUTE-C-README.md section 6.
#
# Usage: sudo ./install-persistent.sh [--bootstrap]
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
[ "$(id -u)" -eq 0 ] || { echo "Run as root: sudo $0"; exit 1; }

# Layout autodetect: unzipped dist bundle (./btintel-vhcid) or repo kit (./build/, ./src/vhcid)
if [ -x "$HERE/btintel-vhcid" ]; then
  VHCID="$HERE/btintel-vhcid"; CTL="$HERE/btintel-ctl"; KEXT="$HERE/IntelPCIeBluetoothTransport.kext"
  ENT="$HERE/launchd/entitlements.plist"; PLIST="$HERE/launchd/com.oxpx2.btintel-vhcid.plist"
else
  VHCID="$HERE/build/btintel-vhcid"; CTL="$HERE/build/btintel-ctl"; KEXT="$HERE/build/IntelPCIeBluetoothTransport.kext"
  ENT="$HERE/src/vhcid/entitlements.plist"; PLIST="$HERE/src/vhcid/com.oxpx2.btintel-vhcid.plist"
fi
FW="$HERE/firmware"
for f in "$VHCID" "$CTL" "$ENT" "$PLIST" "$FW/ibt-00a0-0291-iml.sfi" "$FW/ibt-00a0-0291-pci.sfi" "$FW/ibt-00a0-0291-pci.ddc"; do
  [ -e "$f" ] || { echo "ERROR: missing $f"; exit 1; }
done

DEST="/Library/Application Support/IntelPCIeBT"
LABEL="com.oxpx2.btintel-vhcid"
DPLIST="/Library/LaunchDaemons/$LABEL.plist"

mkdir -p "$DEST/firmware" "$DEST/kext" /usr/local/libexec /usr/local/bin
install -m 644 -o root -g wheel "$FW"/ibt-00a0-0291-iml.sfi "$FW"/ibt-00a0-0291-pci.sfi "$FW"/ibt-00a0-0291-pci.ddc "$DEST/firmware/"
[ -f "$FW/SHA256SUMS.txt" ] && install -m 644 -o root -g wheel "$FW/SHA256SUMS.txt" "$DEST/firmware/"
if [ -d "$KEXT" ]; then
  rm -rf "$DEST/kext/IntelPCIeBluetoothTransport.kext"; cp -R "$KEXT" "$DEST/kext/"
  chown -R root:wheel "$DEST/kext"; chmod -R go-w "$DEST/kext"
fi

install -m 755 -o root -g wheel "$VHCID" /usr/local/libexec/btintel-vhcid
install -m 755 -o root -g wheel "$CTL" /usr/local/bin/btintel-ctl
codesign --force --sign - --entitlements "$ENT" /usr/local/libexec/btintel-vhcid
codesign -d --entitlements - /usr/local/libexec/btintel-vhcid 2>&1 | grep -q 'host-controller-interface' \
  || { echo "ERROR: entitlement missing after signing"; exit 1; }

install -m 644 -o root -g wheel "$PLIST" "$DPLIST"
plutil -lint "$DPLIST"
touch /var/log/btintel-vhcid.log; chmod 644 /var/log/btintel-vhcid.log

echo ">>> Installed. Firmware: $DEST/firmware | daemon: /usr/local/libexec/btintel-vhcid | plist: $DPLIST"
if [ "${1:-}" = "--bootstrap" ]; then
  launchctl bootout "system/$LABEL" 2>/dev/null || true
  launchctl bootstrap system "$DPLIST"
  sleep 20
  launchctl print "system/$LABEL" | grep -E 'state|pid|last exit' | head -4 || true
  system_profiler SPBluetoothDataType | sed -n 1,8p
else
  echo ">>> It will start automatically at next boot. To start it now: sudo $0 --bootstrap"
fi

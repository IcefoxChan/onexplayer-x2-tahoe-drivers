#!/usr/bin/env bash
# test-bt-e476.sh — Safe, non-boot-looping staged B1/B2/B3 tester for macOS 26.7.3 Tahoe
#
# Target hardware: ONEXPLAYER X2 Intel Scorpius Peak PCIe Bluetooth (8086:E476, Subsys 8086:000E)
# Safety guarantees:
#   - NEVER touches /Volumes/EFI, OpenCore config.plist, /Library/Extensions, or disk partitions.
#   - Loads IntelPCIeBluetoothTransport.kext strictly from /tmp via runtime `kmutil load`.
#   - Saves full dmesg + ioreg + CLI logs to /Volumes/UNPLUGGED/logs/bt-e476/ (or /tmp/logs/bt-e476/).

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"

# Locate binaries whether invoked from repo kit root (./build/) or unzipped dist bundle (./)
if [ -d "$SCRIPT_DIR/build/IntelPCIeBluetoothTransport.kext" ]; then
    KEXT_SRC="$SCRIPT_DIR/build/IntelPCIeBluetoothTransport.kext"
    CLI_BIN="$SCRIPT_DIR/build/btintel-ctl"
    VHCID_BIN="$SCRIPT_DIR/build/btintel-vhcid"
else
    KEXT_SRC="$SCRIPT_DIR/IntelPCIeBluetoothTransport.kext"
    CLI_BIN="$SCRIPT_DIR/btintel-ctl"
    VHCID_BIN="$SCRIPT_DIR/btintel-vhcid"
fi

FW_DIR="$SCRIPT_DIR/firmware"
TMP_KEXT="/tmp/IntelPCIeBluetoothTransport.kext"
BUNDLE_ID="org.onexplayer.driver.IntelPCIeBluetoothTransport"

if [ -d "/Volumes/UNPLUGGED" ] && [ -w "/Volumes/UNPLUGGED" ]; then
    LOG_ROOT="/Volumes/UNPLUGGED/logs/bt-e476"
else
    LOG_ROOT="/tmp/logs/bt-e476"
fi
mkdir -p "$LOG_ROOT"
STAMP="$(date +%Y%m%d-%H%M%S)"

require_root() {
    if [ "$(id -u)" -ne 0 ]; then
        echo "ERROR: Please run with sudo: sudo $0 $*"
        exit 1
    fi
}

require_artifacts() {
    for p in "$KEXT_SRC" "$CLI_BIN" "$VHCID_BIN"; do
        if [ ! -e "$p" ]; then
            echo "ERROR: Missing built artifact: $p"
            echo "Run ./build-local-macos.sh first (or download CI artifact)."
            exit 1
        fi
    done
}

capture_diagnostics() {
    local tag="$1"
    local log_dir="$LOG_ROOT/${STAMP}-${tag}"
    mkdir -p "$log_dir"
    echo ">>> Saving diagnostics to $log_dir ..."

    {
        echo "=== Timestamp: $(date -u +%Y-%m-%dT%H:%M:%SZ) ==="
        sw_vers
        uname -a
        echo "=== boot-args ==="
        nvram boot-args 2>/dev/null || true
        echo "=== kmutil showloaded (BT/Intel/Lilu/BlueToolFixup) ==="
        kmutil showloaded 2>/dev/null | grep -iE "IntelPCIeBT|IntelPCIeBluetooth|BlueToolFixup|Lilu|Bluetooth|UserHCI" || true
    } > "$log_dir/system-summary.txt"

    dmesg 2>/dev/null | grep -iE "IntelPCIeBT|E476|BTPC|UserHCI|BlueToolFixup|bluetooth" > "$log_dir/dmesg-bt.txt" || true
    dmesg 2>/dev/null > "$log_dir/dmesg-full.txt" || true

    ioreg -r -n IntelPCIeBluetoothTransport -l > "$log_dir/ioreg-driver.txt" 2>&1 || true
    ioreg -r -n BTPC -l > "$log_dir/ioreg-pci-btpc.txt" 2>&1 || true
    ioreg -p IOUSB -l > "$log_dir/ioreg-usb.txt" 2>&1 || true
    log show --last 2m --predicate 'eventMessage CONTAINS "IntelPCIeBT" OR process == "bluetoothd" OR process == "btintel-vhcid"' > "$log_dir/unified-log.txt" 2>&1 || true

    echo "[OK] Diagnostics written to $log_dir"
}

load_kext_runtime() {
    if kmutil showloaded --list-only 2>/dev/null | grep -q "$BUNDLE_ID"; then
        echo ">>> $BUNDLE_ID is already loaded."
        return 0
    fi

    echo ">>> Preparing temporary root:wheel copy at $TMP_KEXT (never touches /Library/Extensions)..."
    rm -rf "$TMP_KEXT"
    cp -R "$KEXT_SRC" "$TMP_KEXT"
    chown -R root:wheel "$TMP_KEXT"
    chmod -R 755 "$TMP_KEXT"

    echo ">>> Loading $TMP_KEXT via kmutil load..."
    kmutil load -p "$TMP_KEXT"
    sleep 1

    if ! kmutil showloaded --list-only 2>/dev/null | grep -q "$BUNDLE_ID"; then
        echo "ERROR: $BUNDLE_ID did not appear in kmutil showloaded!"
        capture_diagnostics "b1-load-fail"
        exit 1
    fi
    echo "[OK] $BUNDLE_ID loaded cleanly!"
}

run_b1() {
    echo "============================================================"
    echo " Stage B1: PCIe BAR0 + CSR Reset + MSI-X + DMA + ROM Boot"
    echo "============================================================"
    echo ">>> Checking PCIe device 8086:E476 (PC00.BTPC) in IORegistry..."
    ioreg -r -n BTPC -w0 | grep -E "vendor-id|device-id|subsystem-id|class-code|name" || true

    load_kext_runtime

    echo ">>> Checking IORegistry properties on IntelPCIeBluetoothTransport..."
    ioreg -r -n IntelPCIeBluetoothTransport -w0 | grep -E "IntelBT-|IOClass|IOUserClientClass" || true

    echo ">>> Querying driver status via btintel-ctl..."
    "$CLI_BIN" status

    echo ">>> Probing ROM bootloader via HCI_Intel_Read_Version (0xFC05)..."
    "$CLI_BIN" probe

    capture_diagnostics "b1-ok"
    echo "[PASS] Stage B1 completed! Proceed to: sudo $0 b2"
}

run_b2() {
    echo "============================================================"
    echo " Stage B2: Scorpius Peak Firmware Boot (IML->OPFW->D0->DDC)"
    echo "           + Standard HCI_Reset / Read_Version / Read_BD_ADDR"
    echo "============================================================"
    echo ">>> Verifying firmware SHA-256 checksums..."
    (cd "$FW_DIR" && shasum -a 256 -c SHA256SUMS.txt)

    load_kext_runtime

    echo ">>> Running btintel-ctl bringup $FW_DIR ..."
    set +e
    "$CLI_BIN" bringup "$FW_DIR" 2>&1 | tee "$LOG_ROOT/${STAMP}-b2-cli.txt"
    b2_rc="${PIPESTATUS[0]}"
    set -e
    if [ "$b2_rc" -ne 0 ]; then
        capture_diagnostics "b2-fail"
        echo "[FAIL] Stage B2 exited with code $b2_rc (see $LOG_ROOT/${STAMP}-b2-cli.txt)"
        exit "$b2_rc"
    fi

    capture_diagnostics "b2-ok"
    echo "[PASS] Stage B2 completed! Proceed to: sudo $0 b3"
}

run_b3() {
    if launchctl print system/com.oxpx2.btintel-vhcid >/dev/null 2>&1; then
        echo ">>> LaunchDaemon com.oxpx2.btintel-vhcid is already loaded and owns btintel-vhcid; not starting a second copy."
        launchctl print system/com.oxpx2.btintel-vhcid | grep -E 'state|pid|last exit' | head -4 || true
        system_profiler SPBluetoothDataType 2>/dev/null | sed -n 1,8p
        echo ">>> To test a different binary: sudo launchctl bootout system/com.oxpx2.btintel-vhcid  (then re-run b3)"
        return 0
    fi
    echo "============================================================"
    echo " Stage B3: IOUSBHostControllerInterface VHCI -> bluetoothd"
    echo "============================================================"
    load_kext_runtime

    echo ">>> Checking BlueToolFixup & AMFI boot-args..."
    nvram boot-args 2>/dev/null || true
    if kmutil showloaded --list-only 2>/dev/null | grep -q "as.acidanthera.BlueToolFixup"; then
        echo "[OK] BlueToolFixup.kext is loaded."
    else
        echo "WARNING: BlueToolFixup.kext is NOT loaded! macOS bluetoothd may reject non-Apple VID 0x8087."
        echo "         Add prebuilt/BlueToolFixup.kext (with Lilu) + boot-args: -btlfxboardid -btlfxallowanyaddr -btlfxa2dpcheck"
    fi

    echo ">>> Checking btintel-vhcid entitlement..."
    codesign -dv --entitlements :- "$VHCID_BIN" 2>&1 | grep -q "com.apple.developer.usb.host-controller-interface" \
        || { echo "ERROR: btintel-vhcid missing com.apple.developer.usb.host-controller-interface entitlement!"; exit 1; }

    echo ">>> Launching btintel-vhcid (foreground; Press Ctrl-C to stop cleanly)..."
    "$VHCID_BIN" --firmware-dir "$FW_DIR" --verbose > "$LOG_ROOT/${STAMP}-b3-vhcid.log" 2>&1 &
    local vhci_pid=$!

    sleep 3
    if ! kill -0 "$vhci_pid" 2>/dev/null; then
        echo "ERROR: btintel-vhcid exited early! Log:"
        cat "$LOG_ROOT/${STAMP}-b3-vhcid.log"
        capture_diagnostics "b3-vhci-exit"
        exit 1
    fi

    echo ">>> Virtual USB Bluetooth device check (system_profiler SPUSBDataType):"
    system_profiler SPUSBDataType 2>/dev/null | grep -A 12 -iE "Scorpius|0x8087|Bluetooth" || true

    echo ">>> Bluetooth stack check (system_profiler SPBluetoothDataType):"
    system_profiler SPBluetoothDataType 2>/dev/null | head -n 35 || true

    capture_diagnostics "b3-running"
    echo ">>> btintel-vhcid is active (PID $vhci_pid). Live log: $LOG_ROOT/${STAMP}-b3-vhcid.log"
    echo ">>> Open System Settings -> Bluetooth now to verify scanning/pairing. Press Ctrl-C to stop."
    trap 'echo ""; echo ">>> Stopping btintel-vhcid ($vhci_pid)..."; kill -TERM "$vhci_pid" 2>/dev/null || true; wait "$vhci_pid" 2>/dev/null || true; capture_diagnostics "b3-stopped"; exit 0' INT TERM
    tail -f "$LOG_ROOT/${STAMP}-b3-vhcid.log" &
    local tail_pid=$!
    wait "$vhci_pid" || true
    kill "$tail_pid" 2>/dev/null || true
}

run_unload() {
    echo ">>> Stopping any running btintel-vhcid..."
    pkill -TERM -x btintel-vhcid 2>/dev/null || true
    sleep 1
    if kmutil showloaded --list-only 2>/dev/null | grep -q "$BUNDLE_ID"; then
        echo ">>> Unloading $BUNDLE_ID via kmutil unload..."
        kmutil unload -b "$BUNDLE_ID"
    else
        echo ">>> $BUNDLE_ID is not currently loaded."
    fi
    rm -rf "$TMP_KEXT"
    capture_diagnostics "unloaded"
    echo "[OK] Clean unload complete."
}

usage() {
    cat <<EOF
Usage: sudo $0 <stage>
  b1      Stage B1: runtime kmutil load + BAR0/MSI-X/DMA/ROM alive + TLV probe
  b2      Stage B2: upload real IML/OPFW/DDC firmware + HCI_Reset / Version / BD_ADDR test
  b3      Stage B3: start btintel-vhcid (IOUSBHostControllerInterface) -> macOS bluetoothd
  unload  Stop btintel-vhcid and unload kext cleanly
  logs    Capture dmesg + ioreg snapshot into $LOG_ROOT
EOF
}

STAGE="${1:-}"
case "$STAGE" in
    b1)     require_root "$@"; require_artifacts; run_b1 ;;
    b2)     require_root "$@"; require_artifacts; run_b2 ;;
    b3)     require_root "$@"; require_artifacts; run_b3 ;;
    unload) require_root "$@"; run_unload ;;
    logs)   require_root "$@"; capture_diagnostics "manual" ;;
    *)      usage; exit 1 ;;
esac

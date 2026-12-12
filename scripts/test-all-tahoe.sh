#!/bin/bash
set -euo pipefail

BASE="/Volumes/UNPLUGGED/ONEXPLAYER-X2-Hackintosh"
LOG_ROOT="/Volumes/UNPLUGGED/logs"
TS="$(date +%Y%m%d-%H%M%S)"
B370_ZIP="$BASE/compiled-artifacts/b370-gpu/MeowXE3-1.0.14-b370.zip"
BT_ZIP="$BASE/compiled-artifacts/bt-pcie-e476/oxpx2-bt-pcie-e476-tahoe.zip"
B370_SCRIPTS="$BASE/build-kits/b370-gpu/stage1-2-prebuilt"

usage() {
cat <<EOF
========================================================================
 ONEXPLAYER X2 (Panther Lake / Arc B370) — macOS 26.7.3 Bring-Up Helper
========================================================================
Usage: sudo bash $0 <command>

  status        Check Touchpad, Audio, Wi-Fi 7 (E440), GPU, and disable S0ix sleep
  wifi-logs     Collect full Wi-Fi 7 BE201 (8086:E440) diagnostics -> /Volumes/UNPLUGGED/logs
  gpu-install   Install patched MeowXE3-1.0.14-b370 (with 270 deg rotation + xe3lpd_dmc.bin) INACTIVE
  gpu-display   Arm safe ONE-SHOT B370 display-only test (reboot to test)
  gpu-rotate    Arm safe ONE-SHOT B370 full Metal + 270 deg upright landscape test (reboot to test)
  gpu-logs      Collect B370 GPU / panic / dmesg logs -> /Volumes/UNPLUGGED/logs
  bt-b1         Run safe runtime-only PCIe BT E476 Stage B1 (BAR0/MSI-X/ROM probe)
  bt-b2         Run safe runtime-only PCIe BT E476 Stage B2 (3-stage firmware + BD_ADDR)
  bt-b3         Run safe runtime-only PCIe BT E476 Stage B3 (VHCI daemon -> System Bluetooth)
  collect-all   Collect ALL logs (Wi-Fi + GPU + BT + I2C + Audio + Panics) -> /Volumes/UNPLUGGED/logs
EOF
}

cmd="${1:-help}"
mkdir -p "$LOG_ROOT"

case "$cmd" in
  status)
    echo "=== 1. Disabling Panther Lake S0ix sleep (prevents wake freeze) ==="
    pmset -a sleep 0 standby 0 autopoweroff 0 powernap 0 proximitywake 0 tcpkeepalive 0 disablesleep 1 || true
    echo ""
    echo "=== 2. Wi-Fi 7 BE201 (8086:E440) Quick Check ==="
    kextstat | grep -iE "AirportItlwm|BlueTool|VoodooI2C|SimpleHDA|AppleALC|MeowXE3" || true
    ifconfig -a | grep -E "^en[0-9]:|status:|inet " || true
    ioreg -r -n CNVW -d 3 | grep -iE "AirportItlwm|Firmware|PNVM|Startup|Error" || true
    echo ""
    echo "=== 3. Magnetic Touchpad (1A86:1305) Check ==="
    ioreg -r -c VoodooI2CHIDDevice -d 2 | head -n 40 || true
    echo ""
    echo "=== 4. Audio Check ==="
    system_profiler SPAudioDataType | head -n 35 || true
    ;;

  wifi-logs)
    bash "$BASE/build-kits/wifi-be201-e440/test-wifi-e440.sh"
    ;;

  gpu-install)
    if [ ! -f "$B370_ZIP" ]; then
        echo "ERROR: Missing $B370_ZIP"
        exit 1
    fi
    echo ">>> Installing patched MeowXE3-1.0.14-b370 (with 270 deg rotation + xe3lpd_dmc.bin) in INACTIVE mode..."
    bash "$B370_SCRIPTS/1-install-prebuilt-inactive.sh" "$B370_ZIP"
    echo ""
    echo ">>> If System Settings > Privacy & Security asks to Allow MeowXE3, click Allow and reboot ONCE normally."
    echo ">>> After that reboot, run: sudo bash $0 gpu-display  (or gpu-rotate)"
    ;;

  gpu-display)
    bash "$B370_SCRIPTS/2-test-b370-oneshot.sh" display
    ;;

  gpu-rotate)
    bash "$B370_SCRIPTS/2-test-b370-oneshot.sh" rotate
    ;;

  gpu-logs)
    bash "$B370_SCRIPTS/3-collect-logs.sh" "${2:-b370}"
    ;;

  bt-b1|bt-b2|bt-b3)
    STAGE="${cmd#bt-}"
    BT_TMP="/tmp/oxpx2-bt-e476"
    rm -rf "$BT_TMP" && mkdir -p "$BT_TMP"
    ditto -x -k "$BT_ZIP" "$BT_TMP"
    BT_DIR=$(echo "$BT_TMP"/oxpx2-bt-pcie-e476-tahoe)
    chmod +x "$BT_DIR/test-bt-e476.sh" "$BT_DIR/btintel-ctl" "$BT_DIR/btintel-vhcid"
    bash "$BT_DIR/test-bt-e476.sh" "$STAGE"
    ;;

  collect-all)
    OUT="$LOG_ROOT/full-$TS"
    mkdir -p "$OUT"
    echo ">>> Collecting unified diagnostics -> $OUT ..."
    sw_vers > "$OUT/00-system.txt"
    uname -a >> "$OUT/00-system.txt"
    nvram -p > "$OUT/01-nvram.txt" 2>&1 || true
    kextstat > "$OUT/02-kextstat.txt" 2>&1 || true
    dmesg > "$OUT/03-dmesg.txt" 2>&1 || true
    ioreg -lw0 > "$OUT/04-ioreg-full.txt" 2>&1 || true
    ifconfig -a > "$OUT/05-ifconfig.txt" 2>&1 || true
    system_profiler SPDisplaysDataType SPAirPortDataType SPBluetoothDataType SPAudioDataType SPUSBDataType > "$OUT/06-sysprofiler.txt" 2>&1 || true
    cp /Library/Logs/DiagnosticReports/*.panic* "$OUT/" 2>/dev/null || true
    bash "$BASE/build-kits/wifi-be201-e440/test-wifi-e440.sh" || true
    bash "$B370_SCRIPTS/3-collect-logs.sh" "all-$TS" || true
    sync
    echo ">>> DONE! All logs saved under $LOG_ROOT (visible in Windows at U:/logs)"
    ;;

  *)
    usage
    ;;
esac
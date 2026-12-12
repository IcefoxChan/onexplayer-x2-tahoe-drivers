#!/usr/bin/env bash
# Safe diagnostic log collector for Intel Wi-Fi 7 BE201 (8086:E440) on macOS 26.7.3 Tahoe
# Read-only hardware/OS inspection; NEVER modifies EFI or disk partitions.
set -euo pipefail

STAMP="$(date +%Y%m%d-%H%M%S)"
if [[ -d "/Volumes/UNPLUGGED" && -w "/Volumes/UNPLUGGED" ]]; then
    LOG_BASE="/Volumes/UNPLUGGED/logs/wifi-e440"
else
    LOG_BASE="${HOME}/Desktop/wifi-e440-logs"
fi

OUT_DIR="${LOG_BASE}/${STAMP}"
mkdir -p "$OUT_DIR"

echo "==> Collecting ONEXPLAYER X2 BE201 (8086:E440) Wi-Fi diagnostics into:"
echo "    $OUT_DIR"

# 1. System & Kernel info
{
    echo "=== sw_vers ==="
    sw_vers
    echo ""
    echo "=== uname -a ==="
    uname -a
    echo ""
    echo "=== nvram boot-args ==="
    nvram boot-args 2>&1 || true
    echo ""
    echo "=== kextstat (AirportItlwm / itlwm / IO80211 / Skywalk) ==="
    kextstat 2>&1 | grep -iE 'itlwm|80211|skywalk|pci' || true
} > "${OUT_DIR}/01-system-kexts.txt"

# 2. IORegistry CNVW (PCI 00:14.3 / 8086:E440) & AirportItlwm properties
{
    echo "=== ioreg CNVW + IOPCIEDeviceWrapper + AirportItlwm ==="
    ioreg -l -w0 -n CNVW 2>&1 || true
    echo ""
    echo "=== ioreg AirportItlwm properties ==="
    ioreg -l -w0 -c IOPCIEDeviceWrapper 2>&1 || true
    echo ""
    echo "=== ioreg AirportItlwm class ==="
    ioreg -l -w0 -c AirportItlwm 2>&1 || true
} > "${OUT_DIR}/02-ioreg-cnvw.txt"

# 3. Kernel ring buffer (dmesg — needs sudo for full output, degrades gracefully without)
if [[ "$EUID" -eq 0 ]]; then
    dmesg > "${OUT_DIR}/03-dmesg-full.txt" 2>&1 || true
elif sudo -n true 2>/dev/null; then
    sudo dmesg > "${OUT_DIR}/03-dmesg-full.txt" 2>&1 || true
else
    echo "NOTE: Run with 'sudo $0' to capture full dmesg kernel ring buffer." > "${OUT_DIR}/03-dmesg-full.txt"
fi
grep -iE 'itlwm|iwx|e440|be201|sc-a0|pnvm|alive|nvm|scan|mld|cnvw|msix|top reset' \
    "${OUT_DIR}/03-dmesg-full.txt" > "${OUT_DIR}/03-dmesg-filtered.txt" 2>&1 || true

# 4. Unified log (last 15 minutes of kernel + Wi-Fi subsystem)
log show --last 15m --style syslog \
    --predicate '(sender == "kernel" AND (eventMessage CONTAINS[c] "itlwm" OR eventMessage CONTAINS[c] "iwx" OR eventMessage CONTAINS[c] "AirportItlwm" OR eventMessage CONTAINS[c] "PNVM" OR eventMessage CONTAINS[c] "ALIVE" OR eventMessage CONTAINS[c] "SC:" OR eventMessage CONTAINS[c] "BE firmware")) OR subsystem == "com.apple.wifi"' \
    > "${OUT_DIR}/04-unified-log-15m.txt" 2>&1 || true

# 5. Network interfaces & Wi-Fi state
{
    echo "=== ifconfig ==="
    ifconfig -a 2>&1 || true
    echo ""
    echo "=== networksetup -listallhardwareports ==="
    networksetup -listallhardwareports 2>&1 || true
    echo ""
    echo "=== system_profiler SPAirPortDataType ==="
    system_profiler SPAirPortDataType 2>&1 || true
} > "${OUT_DIR}/05-network-state.txt"

# 6. Quick human summary
{
    echo "=== QUICK BRING-UP SUMMARY (${STAMP}) ==="
    grep -E 'AirportItlwm-(FirmwarePrefix|FirmwareAPI|PNVMName|StartupStage|FirmwareErrorCount|BEProbe|BERFID|FirmwareMacId)' \
        "${OUT_DIR}/02-ioreg-cnvw.txt" || echo "(No AirportItlwm-* IOReg properties found yet)"
    echo ""
    echo "=== Loaded itlwm kexts ==="
    grep -i 'itlwm' "${OUT_DIR}/01-system-kexts.txt" || echo "(AirportItlwm not loaded)"
} | tee "${OUT_DIR}/00-SUMMARY.txt"

echo ""
echo "==> Done! Share the folder: ${OUT_DIR}"

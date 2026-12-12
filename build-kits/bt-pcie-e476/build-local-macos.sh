#!/usr/bin/env bash
# build-local-macos.sh — Local macOS 26 Tahoe (or macOS 13-15) builder for Route C (8086:E476)
# Safe, read-only toward EFI/system directories; outputs strictly into ./build/

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

echo "=== ONEXPLAYER X2 Route C (Intel Scorpius Peak PCIe BT 8086:E476) Local Build ==="
echo "Host OS : $(sw_vers -productName 2>/dev/null || uname -s) $(sw_vers -productVersion 2>/dev/null || uname -r) ($(uname -m))"

for tool in clang clang++ make codesign shasum plutil; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "ERROR: Required tool '$tool' not found. Install Xcode Command Line Tools: xcode-select --install"
        exit 1
    fi
done

MACKERNELSDK="${MACKERNELSDK:-$SCRIPT_DIR/MacKernelSDK}"
if [ ! -d "$MACKERNELSDK/Headers/IOKit" ] || [ ! -f "$MACKERNELSDK/Library/x86_64/libkmod.a" ]; then
    echo ">>> Cloning acidanthera/MacKernelSDK into $MACKERNELSDK ..."
    git clone --depth 1 https://github.com/acidanthera/MacKernelSDK.git "$MACKERNELSDK"
else
    echo ">>> Using existing MacKernelSDK at $MACKERNELSDK"
fi

echo ">>> Verifying official Intel Scorpius Peak firmware checksums..."
(cd firmware && shasum -a 256 -c SHA256SUMS.txt)

echo ">>> Building kext, btintel-ctl, and btintel-vhcid..."
make MACKERNELSDK="$MACKERNELSDK" clean all verify

echo ""
echo "Build complete! Artifacts in $SCRIPT_DIR/build/:"
ls -la "$SCRIPT_DIR/build/"
echo ""
echo "Next safe bring-up steps (does NOT touch EFI or /Library/Extensions):"
echo "  Stage B1 (KEXT load + ROM probe) : sudo ./test-bt-e476.sh b1"
echo "  Stage B2 (IML/OPFW/DDC + HCI)    : sudo ./test-bt-e476.sh b2"
echo "  Stage B3 (VHCI -> bluetoothd)    : sudo ./test-bt-e476.sh b3"
echo "  Unload cleanly                   : sudo ./test-bt-e476.sh unload"

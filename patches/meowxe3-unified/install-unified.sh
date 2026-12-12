#!/bin/bash
# install-unified.sh - MeowXE3 unified 2026-12-13 (userspace NVMTLDriver + kernel 1.0.17 + Zink P2 + 16:10 display override)
#
# NOTHING IS CHANGED UNLESS YOU ASK FOR IT. Without options this script only checks the archive and prints the plan.
#   sudo ./install-unified.sh --check                 verify SHA256SUMS + signatures, print what would change (default)
#   sudo ./install-unified.sh --userspace --yes       NVMTLDriver.bundle + libnvk_zink.dylib (takes effect after log out/in)
#   sudo ./install-unified.sh --display --yes         cleaned 16:10 DisplayProductID-a23 (takes effect after reboot)
#   sudo ./install-unified.sh --kernel --yes          MeowXE3.kext + MeowXE3Accel.kext 1.0.17, then kmutil AuxKC rebuild
#                                                     (takes effect after the next reboot; approve in System Settings if asked)
#   sudo ./install-unified.sh --all --yes             userspace + display + kernel
# Optional extras (each needs --yes too):
#   --safari-webgl   Option A: ditto userspace/MeowXE3 -> CoreTypes.bundle/Contents/Library/MeowXE3 and (with --kernel in the
#                    same run) point the installed MeowXE3Accel personality MetalPluginName at it. Filesystem Protections off.
#   --fc-prune       turn on the function-constant prune (touch /Library/GPUBundles/nvmtl/fc-prune)
#
# Every run that changes something first saves the live files to backup-live-<timestamp>/ next to this script
# (rollback-unified.sh restores the newest one). Kill switches that need no reinstall:
#   video planes  : sudo touch /var/db/nvmtl-no-host-planes        (then log out/in)
#   ext. desktop  : boot-arg meowxe3-ext-head=0  or  sudo nvram meowxe3-no-ext-head=1
#   logout wd     : sudo sysctl debug.nvaccel_logout_watchdog=0
#   fc prune      : sudo rm /Library/GPUBundles/nvmtl/fc-prune
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
DO_US=0; DO_DISP=0; DO_K=0; DO_SAF=0; DO_FC=0; YES=0
for a in "$@"; do case "$a" in
  --userspace) DO_US=1;; --display) DO_DISP=1;; --kernel) DO_K=1;; --all) DO_US=1; DO_DISP=1; DO_K=1;;
  --safari-webgl) DO_SAF=1;; --fc-prune) DO_FC=1;; --yes) YES=1;; --check) ;;
  *) echo "unknown option $a"; exit 2;; esac; done
[ "$(id -u)" = 0 ] || { echo "run with sudo"; exit 1; }

LE=/Library/Extensions; GB=/Library/GPUBundles
OVR=/Library/Displays/Contents/Resources/Overrides/DisplayVendorID-2278/DisplayProductID-a23
CT=/System/Library/CoreServices/CoreTypes.bundle/Contents/Library/MeowXE3
WORK=/private/var/tmp/meowxe3-unified-20261213

echo "== 1. archive integrity"
( cd "$HERE" && shasum -a 256 -c SHA256SUMS --quiet ) && echo "SHA256SUMS OK"

echo "== 2. unpack the signed bundles onto APFS (the archive volume is exFAT) and verify signatures"
rm -rf "$WORK"; mkdir -p "$WORK"
tar xzf "$HERE/userspace/userspace-bundles.tgz" -C "$WORK"
tar xzf "$HERE/kernel/kernel-bundles.tgz" -C "$WORK"
codesign --verify --strict --deep "$WORK/GPUBundles/NVMTLDriver.bundle"
codesign --verify --strict --deep "$WORK/MeowXE3/NVMTLDriver.bundle"
for k in MeowXE3 MeowXE3Accel; do codesign --verify --strict "$WORK/branded/$k.kext"; plutil -lint "$WORK/branded/$k.kext/Contents/Info.plist" >/dev/null; done
codesign --verify --strict "$WORK/libnvk_zink.dylib"
plutil -lint "$HERE/display/DisplayProductID-a23" >/dev/null
echo "signatures OK"

echo "== 3. plan"
[ $DO_US = 1 ]   && echo "  userspace: $GB/NVMTLDriver.bundle <- unified build; $GB/nvmtl/zink/libnvk_zink.dylib <- Zink Phase 2"
[ $DO_DISP = 1 ] && echo "  display  : $OVR <- cleaned 16:10 override (portrait 1600x2560 entries removed)"
[ $DO_K = 1 ]    && echo "  kernel   : $LE/MeowXE3.kext, $LE/MeowXE3Accel.kext <- 1.0.17 (same bundle ids), then kmutil install --update-all"
[ $DO_SAF = 1 ]  && echo "  safari   : $CT <- userspace/MeowXE3 (+ MetalPluginName switch when --kernel is given)"
[ $DO_FC = 1 ]   && echo "  fc-prune : touch $GB/nvmtl/fc-prune"
[ $((DO_US+DO_DISP+DO_K+DO_SAF+DO_FC)) = 0 ] && { echo "  (nothing selected - check only)"; exit 0; }
[ $YES = 1 ] || { echo "add --yes to apply"; exit 0; }

echo "== 4. backup of the live files"
B="$HERE/backup-live-$(date +%Y%m%d-%H%M%S)"; mkdir -p "$B"
LIST=( "${LE#/}/MeowXE3.kext" "${LE#/}/MeowXE3Accel.kext" "${GB#/}/NVMTLDriver.bundle" "${GB#/}/nvmtl/zink/libnvk_zink.dylib" "${OVR#/}" )
[ -e "$CT" ] && LIST+=( "${CT#/}" )
tar czf "$B/live.tgz" -C / "${LIST[@]}"
echo "$B" > "$HERE/LAST-BACKUP"; echo "backup: $B/live.tgz"

if [ $DO_US = 1 ]; then
  echo "== userspace"
  rm -rf "$GB/NVMTLDriver.bundle.new"; ditto "$WORK/GPUBundles/NVMTLDriver.bundle" "$GB/NVMTLDriver.bundle.new"
  rm -rf "$GB/NVMTLDriver.bundle"; mv "$GB/NVMTLDriver.bundle.new" "$GB/NVMTLDriver.bundle"
  cp "$WORK/libnvk_zink.dylib" "$GB/nvmtl/zink/libnvk_zink.dylib.new" && mv -f "$GB/nvmtl/zink/libnvk_zink.dylib.new" "$GB/nvmtl/zink/libnvk_zink.dylib"
  chown -R root:wheel "$GB/NVMTLDriver.bundle" "$GB/nvmtl/zink/libnvk_zink.dylib"
  codesign --verify --strict --deep "$GB/NVMTLDriver.bundle" && echo "userspace installed (log out/in to load it)"
fi
if [ $DO_FC = 1 ]; then touch "$GB/nvmtl/fc-prune"; echo "fc-prune on"; fi
if [ $DO_DISP = 1 ]; then
  cp "$HERE/display/DisplayProductID-a23" "$OVR"; chown root:wheel "$OVR"; chmod 644 "$OVR"; plutil -lint "$OVR"
fi
if [ $DO_SAF = 1 ]; then
  echo "== safari webgl option a"
  mkdir -p "$(dirname "$CT")"; rm -rf "$CT.new"; ditto "$WORK/MeowXE3" "$CT.new"; rm -rf "$CT"; mv "$CT.new" "$CT"; chown -R root:wheel "$CT"
  codesign --verify --strict --deep "$CT/NVMTLDriver.bundle"
fi
if [ $DO_K = 1 ]; then
  echo "== kernel"
  for k in MeowXE3 MeowXE3Accel; do
    rm -rf "$LE/$k.kext.new"; ditto "$WORK/branded/$k.kext" "$LE/$k.kext.new"
    rm -rf "$LE/$k.kext"; mv "$LE/$k.kext.new" "$LE/$k.kext"
    chown -R root:wheel "$LE/$k.kext"; chmod -R 755 "$LE/$k.kext"
  done
  if [ $DO_SAF = 1 ]; then
    /usr/libexec/PlistBuddy -c "Set :IOKitPersonalities:NVAccel:MetalPluginName ../CoreServices/CoreTypes.bundle/Contents/Library/MeowXE3/NVMTLDriver" "$LE/MeowXE3Accel.kext/Contents/Info.plist"
    codesign -fs - "$LE/MeowXE3Accel.kext"
  fi
  for k in MeowXE3 MeowXE3Accel; do codesign --verify --strict "$LE/$k.kext"; echo "$k $(/usr/libexec/PlistBuddy -c 'Print :CFBundleVersion' "$LE/$k.kext/Contents/Info.plist")"; done
  kmutil install --update-all
  echo "kernel staged in the AuxKC: reboot to activate (keep OpenCore boot-arg meowxe3-ext-head=0 ready as fallback)"
fi
echo "done. rollback: sudo $HERE/rollback-unified.sh [--yes]"

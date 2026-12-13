#!/bin/bash
# install-unified-1.0.18.sh - MeowXE3 1.0.18 unified (ONEXPLAYER X2, macOS 26 Tahoe, Arc B370 / Xe3)
#   kernel   : MeowXE3.kext + MeowXE3Accel.kext 1.0.18 -> /Library/Extensions, then kmutil install --update-all (AuxKC)
#              (1.0.17 S4/ext-display/HiDPI 0119/logout watchdog/extended head + MOVNTI fast copy + GGTT direct scan-out
#               (opt-in meowxe3-direct-scanout=1) + 0121 GOP logo preserve (opt-out meowxe3-no-gop-preserve=1))
#   userspace: /Library/GPUBundles/NVMTLDriver.bundle (1.0.17 plugin + Intel VideoToolbox HW decode hook),
#              nvmtl/{libvulkan_intel (Mesa 26.3.0 Vulkan Video), libintelxeav1dec, libavcodec.63, libavutil.61},
#              nvmtl/zink/libnvk_zink.dylib (Zink P2)
#   display  : cleaned 16:10 DisplayProductID-a23
#   fc-prune : touch /Library/GPUBundles/nvmtl/fc-prune
# Default (no options) = check only.  sudo ./install-unified-1.0.18.sh --all --yes [--backup DIR]
# A failing kmutil step restores the backup automatically (and rebuilds the AuxKC again) and exits 1.
set -uo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
DO_US=0; DO_DISP=0; DO_K=0; DO_FC=0; YES=0; BK=""
while [ $# -gt 0 ]; do case "$1" in
  --userspace) DO_US=1;; --display) DO_DISP=1;; --kernel) DO_K=1;; --fc-prune) DO_FC=1;;
  --all) DO_US=1; DO_DISP=1; DO_K=1; DO_FC=1;; --yes) YES=1;; --check) ;;
  --backup) shift; BK=$1;; *) echo "unknown option $1"; exit 2;; esac; shift; done
[ "$(id -u)" = 0 ] || { echo "run with sudo"; exit 1; }
die() { echo "FATAL: $*"; exit 1; }
LE=/Library/Extensions; GB=/Library/GPUBundles
OVR=/Library/Displays/Contents/Resources/Overrides/DisplayVendorID-2278/DisplayProductID-a23
WORK=/private/var/tmp/meowxe3-unified-1.0.18

echo "== 1. archive integrity"
( cd "$HERE" && shasum -a 256 -c SHA256SUMS --quiet ) || die "SHA256SUMS mismatch"; echo "SHA256SUMS OK"
echo "== 2. unpack onto APFS + verify"
rm -rf "$WORK"; mkdir -p "$WORK"
tar xzf "$HERE/kernel-bundles.tgz" -C "$WORK" || die "kernel tgz"
tar xzf "$HERE/userspace-bundles.tgz" -C "$WORK" || die "userspace tgz"
for k in MeowXE3 MeowXE3Accel; do
  codesign --verify --strict --deep "$WORK/branded/$k.kext" || die "$k signature"
  plutil -lint "$WORK/branded/$k.kext/Contents/Info.plist" >/dev/null || die "$k plist"
  [ "$(/usr/libexec/PlistBuddy -c 'Print :CFBundleVersion' "$WORK/branded/$k.kext/Contents/Info.plist")" = 1.0.18 ] || die "$k version"
done
codesign --verify --strict --deep "$WORK/GPUBundles/NVMTLDriver.bundle" || die "NVMTLDriver.bundle signature"
for f in libvulkan_intel libintelxeav1dec libavcodec.63 libavutil.61; do codesign --verify --strict "$WORK/GPUBundles/nvmtl/$f.dylib" || die "$f"; done
codesign --verify --strict "$WORK/libnvk_zink.dylib" || die "libnvk_zink"
plutil -lint "$HERE/DisplayProductID-a23" >/dev/null || die "display plist"
echo "signatures + plists OK"
[ $((DO_US+DO_DISP+DO_K+DO_FC)) = 0 ] && { echo "(check only)"; exit 0; }
[ $YES = 1 ] || { echo "add --yes to apply"; exit 0; }

echo "== 3. full backup of the live files"
[ -n "$BK" ] || BK="$HERE/backup-live-$(date +%Y%m%d-%H%M%S)"
mkdir -p "$BK" || die "backup dir"
LIST=( Library/Extensions/MeowXE3.kext Library/Extensions/MeowXE3Accel.kext Library/GPUBundles )
[ -e "$OVR" ] && LIST+=( Library/Displays/Contents/Resources/Overrides/DisplayVendorID-2278/DisplayProductID-a23 )
COPYFILE_DISABLE=1 tar czf "$BK/live.tgz" -C / "${LIST[@]}" || die "backup tar"
tar tzf "$BK/live.tgz" > "$BK/live.list" || die "backup unreadable"
for k in MeowXE3 MeowXE3Accel; do echo "$k $(/usr/libexec/PlistBuddy -c 'Print :CFBundleVersion' $LE/$k.kext/Contents/Info.plist)"; done > "$BK/live-versions.txt"
kextstat 2>/dev/null | grep -i meowxe3 >> "$BK/live-versions.txt"
( cd "$BK" && shasum -a 256 live.tgz > SHA256SUMS )
echo "$BK" > /var/db/meowxe3-last-backup; echo "backup: $BK/live.tgz ($(du -h "$BK/live.tgz" | cut -f1), $(wc -l < "$BK/live.list") entries)"

restore() {
  echo "!! restoring the backup"; rm -rf "$LE/MeowXE3.kext" "$LE/MeowXE3Accel.kext" "$GB"
  tar xzf "$BK/live.tgz" -C / && kmutil install --update-all; echo "!! restored (rc=$?)"; }

if [ $DO_US = 1 ]; then
  echo "== userspace"
  rm -rf "$GB/NVMTLDriver.bundle.new"; ditto "$WORK/GPUBundles/NVMTLDriver.bundle" "$GB/NVMTLDriver.bundle.new" || { restore; die userspace; }
  rm -rf "$GB/NVMTLDriver.bundle"; mv "$GB/NVMTLDriver.bundle.new" "$GB/NVMTLDriver.bundle"
  for f in libvulkan_intel libintelxeav1dec libavcodec.63 libavutil.61; do install -m 755 -o root -g wheel "$WORK/GPUBundles/nvmtl/$f.dylib" "$GB/nvmtl/$f.dylib.new" && mv -f "$GB/nvmtl/$f.dylib.new" "$GB/nvmtl/$f.dylib" || { restore; die "$f"; }; done
  install -m 755 -o root -g wheel "$WORK/libnvk_zink.dylib" "$GB/nvmtl/zink/libnvk_zink.dylib.new" && mv -f "$GB/nvmtl/zink/libnvk_zink.dylib.new" "$GB/nvmtl/zink/libnvk_zink.dylib"
  chown -R root:wheel "$GB/NVMTLDriver.bundle"
  codesign --verify --strict --deep "$GB/NVMTLDriver.bundle" || { restore; die "installed bundle signature"; }
  for f in libvulkan_intel libintelxeav1dec libavcodec.63 libavutil.61; do codesign --verify --strict "$GB/nvmtl/$f.dylib" || { restore; die "$f installed"; }; done
  mkdir -p /usr/local/bin; install -m 755 "$HERE/nvmtl-prewarm.sh" /usr/local/bin/nvmtl-prewarm.sh || true
  echo "userspace installed"
fi
if [ $DO_FC = 1 ]; then touch "$GB/nvmtl/fc-prune"; echo "fc-prune on ($GB/nvmtl/fc-prune)"; fi
if [ $DO_DISP = 1 ]; then
  mkdir -p "$(dirname "$OVR")"; cp "$HERE/DisplayProductID-a23" "$OVR"; chown root:wheel "$OVR"; chmod 644 "$OVR"; plutil -lint "$OVR" || { restore; die display; }
fi
if [ $DO_K = 1 ]; then
  echo "== kernel"
  for k in MeowXE3 MeowXE3Accel; do
    rm -rf "$LE/$k.kext.new"; ditto "$WORK/branded/$k.kext" "$LE/$k.kext.new" || { restore; die "$k copy"; }
    rm -rf "$LE/$k.kext"; mv "$LE/$k.kext.new" "$LE/$k.kext"
    chown -R root:wheel "$LE/$k.kext"; chmod -R 755 "$LE/$k.kext"
    codesign --verify --strict --deep "$LE/$k.kext" || { restore; die "$k installed signature"; }
    plutil -lint "$LE/$k.kext/Contents/Info.plist" >/dev/null || { restore; die "$k installed plist"; }
    echo "$k $(/usr/libexec/PlistBuddy -c 'Print :CFBundleVersion' "$LE/$k.kext/Contents/Info.plist")"
  done
  KL=/private/var/tmp/meowxe3-kmutil-1.0.18.log
  kmutil install --update-all > "$KL" 2>&1; KRC=$?
  cat "$KL"
  NERR=$(grep -ciE 'error|fail|invalid|rejected|unable' "$KL")
  echo "kmutil rc=$KRC, error lines=$NERR"
  if [ $KRC != 0 ] || [ "$NERR" != 0 ]; then restore; die "kmutil failed - 1.0.15 restored, DO NOT REBOOT"; fi
  echo "KMUTIL_OK: AuxKC rebuilt with 1.0.18 (reboot to activate)"
fi
echo "INSTALL_OK. rollback: sudo $HERE/rollback-unified-1.0.18.sh --yes [backup dir]"


#!/bin/bash
# isolated offline build of MeowXE3 1.0.20 = 1.0.19 tree (63e37c7) + joj38 HiDPI + joj43 wake patches; same pipeline as postboot-fix/xfer/x2-build.sh; nothing installed
set -uo pipefail
B=/private/tmp/meow-build-1020; R=$B/kernel-work; SRC=$R/build/gpu-src
mkdir -p $R/stage $SRC/kpi
cp -R $B/xfer/stage/. $R/stage/
fetch() { local dir=$1 url=$2 rev=$3; shift 3
  [ -d "$dir/.git" ] || { git init -q "$dir"; git -C "$dir" remote add origin "$url"; }
  if [ $# -gt 0 ]; then git -C "$dir" sparse-checkout init --cone >/dev/null 2>&1 || true; git -C "$dir" sparse-checkout set "$@"; fi
  echo "== $(basename $dir) @ $rev"; git -C "$dir" fetch -q --depth 1 --filter=blob:none origin "$rev" && git -C "$dir" -c advice.detachedHead=false checkout -q -f FETCH_HEAD; }
fetch $SRC/kpi/drm-kmod https://github.com/freebsd/drm-kmod c16de0f9fa84f70b9551f69fde837a7f3a73c0e9 || exit 1
git -C $SRC/kpi/drm-kmod reset -q --hard
for p in $R/stage/patches/ericek-drm-kmod/*.patch $R/stage/patches/0052-*.patch $R/stage/patches/0060-*.patch $R/stage/patches/0062-*.patch $R/stage/patches/0064-*.patch $R/stage/patches/0076-*.patch $R/stage/patches/0078-*.patch $R/stage/patches/0100-*.patch $R/stage/patches/0104-*.patch $R/stage/patches/0109-*.patch $R/stage/patches/0114-*.patch; do
  git -C $SRC/kpi/drm-kmod apply --whitespace=nowarn "$p" || echo "DRM PATCH FAIL $p"; done
fetch $SRC/kpi/freebsd-src https://github.com/freebsd/freebsd-src d2145e9b96448da34d3cfede24c509af6d830c92 sys/compat sys/contrib/ck sys/contrib/dev/acpica || exit 1
fetch $SRC/linux-6.14 https://github.com/torvalds/linux v6.14 drivers/gpu/drm/xe include/uapi || { echo LINUX FETCH FAIL; exit 1; }
[ -e "$SRC/linux" ] || ln -s linux-6.14 "$SRC/linux"
rm -rf $SRC/xkpi; cp -R $R/stage/gpu-port/xkpi $SRC/xkpi
cd $SRC/xkpi
PY=$(command -v python3)
for f in *.sh kext/*.sh kext-npu/*.sh; do [ -f "$f" ] || continue
  sed -i '' -e "s|/opt/homebrew/bin/python3|$PY|g" -e "s|/Volumes/MiniData/build/gpu-src|$SRC|g" "$f"; done
chmod +x ./*.sh kext/*.sh
echo "== FULL build 1.0.20"
NULLMOTH_BUILD_ROOT=$R ./build-guest.sh all $R/out > $B/build.log 2>&1; echo "BUILD EXIT $?"; tail -6 $B/build.log
mkdir -p $B/wlogs; for d in logs logs-xe xnulogs lklogs srclogs logs-i915; do [ -d $d ] && cp -R $d $B/wlogs/; done; cp rt.out $B/wlogs/ 2>/dev/null
echo ALL_END

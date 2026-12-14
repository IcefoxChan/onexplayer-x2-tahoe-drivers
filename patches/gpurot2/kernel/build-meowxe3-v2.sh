#!/bin/bash
# MeowXE3 1.0.24 = 1.0.21 + gfx-gpurot (prerotated direct scan-out) + gfx-gpurot 2 (persistent GGTT map, rearm, commit stats)
set -uo pipefail
G=/private/tmp/meow-build-gpurot; OLD=/private/tmp/meow-build-1020/kernel-work; NEW=$G/kw
rm -rf $NEW; cp -c -R $OLD $NEW || exit 1
X=$NEW/build/gpu-src/xkpi
cd $X
grep -rlI "$OLD" . --exclude-dir=logs --exclude-dir=lklogs --exclude-dir=srclogs --exclude-dir=xnulogs --exclude-dir=logs-xe --exclude-dir=logs-i915 --exclude='*.o' --exclude='*.d' 2>/dev/null | while read -r f; do sed -i '' "s#$OLD#$NEW#g" "$f"; done
cp /private/tmp/meow-build-1020/orig-1021/nmx_page.c $X/bsdcompat/src/nmx_page.c
cp /private/tmp/meow-build-1020/orig-1021/ttm_pool.c $NEW/build/gpu-src/kpi/drm-kmod/drivers/gpu/drm/ttm/ttm_pool.c
/usr/bin/python3 $G/gpurot2.py || exit 1
NULLMOTH_BUILD_ROOT=$NEW ./build-guest.sh all $G/out-meowxe3-v2 > $G/build-meowxe3-v2.log 2>&1; echo "BUILD EXIT $?" >> $G/build-meowxe3-v2.log
tail -6 $G/build-meowxe3-v2.log

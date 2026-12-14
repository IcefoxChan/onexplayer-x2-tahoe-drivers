#!/bin/bash
# MeowXE3 1.0.21 + gfx-gpurot (prerotated direct scan-out on the panel). APFS clone of meow-build-1020/kernel-work, paths rewritten.
set -uo pipefail
G=/private/tmp/meow-build-gpurot; OLD=/private/tmp/meow-build-1020/kernel-work; NEW=$G/kw
rm -rf $NEW; cp -c -R $OLD $NEW || exit 1
X=$NEW/build/gpu-src/xkpi
cd $X
grep -rlI "$OLD" . --exclude-dir=logs --exclude-dir=lklogs --exclude-dir=srclogs --exclude-dir=xnulogs --exclude-dir=logs-xe --exclude-dir=logs-i915 --exclude='*.o' --exclude='*.d' 2>/dev/null | while read -r f; do sed -i '' "s#$OLD#$NEW#g" "$f"; done
echo "left: $(grep -rlI "$OLD" . --exclude-dir=logs --exclude-dir=lklogs --exclude-dir=srclogs --exclude-dir=xnulogs --exclude-dir=logs-xe --exclude-dir=logs-i915 --exclude='*.o' --exclude='*.d' 2>/dev/null | wc -l)"
# 1.0.21 sources (undo the staged, unstable 1.0.22 allocator diff)
cp /private/tmp/meow-build-1020/orig-1021/nmx_page.c $X/bsdcompat/src/nmx_page.c
cp /private/tmp/meow-build-1020/orig-1021/ttm_pool.c $NEW/build/gpu-src/kpi/drm-kmod/drivers/gpu/drm/ttm/ttm_pool.c
# gfx-gpurot
python3 - <<'PY'
p='/private/tmp/meow-build-gpurot/kw/build/gpu-src/xkpi/xnu/nmx_fb.cpp'; s=open(p).read()
a='    if (head == 0 && (rotFlags & NMX_SCANOUT_ROT_MASK)) return kIOReturnUnsupported;    /* the CPU rotates those */'
assert s.count(a)==1
s=s.replace(a,'''    /* the CPU rotates those, unless NMXAccel hands over a surface the GPU already rotated into the panel's physical
       orientation (gfx-gpurot: NVMTL's scan-out companions, flag NMX_SCANOUT_PREROTATED) */
    if (head == 0 && (rotFlags & NMX_SCANOUT_ROT_MASK) && !(q->flags & NMX_SCANOUT_PREROTATED)) return kIOReturnUnsupported;''')
b='#define NMX_SCANOUT_ABI_VERSION 2u'
assert s.count(b)==1
s=s.replace(b, b+'''
#define NMX_SCANOUT_PREROTATED 0x100u   /* gfx-gpurot: q->flags, the surface is already in the panel's physical orientation */''')
open(p,'w').write(s); print('nmx_fb.cpp patched')
PY
cd $X
NULLMOTH_BUILD_ROOT=$NEW ./build-guest.sh all $G/out-meowxe3 > $G/build-meowxe3.log 2>&1; echo "BUILD EXIT $?" >> $G/build-meowxe3.log
tail -6 $G/build-meowxe3.log

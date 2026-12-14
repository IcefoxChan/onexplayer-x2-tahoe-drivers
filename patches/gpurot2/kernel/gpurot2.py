import sys
X='/private/tmp/meow-build-gpurot/kw/build/gpu-src/xkpi'
def sub(p,a,b,cnt=1):
    s=open(p).read(); assert s.count(a)==cnt,(p,a[:60],s.count(a)); s=s.replace(a,b); open(p,'w').write(s)
# ---- nmx_fb.cpp: prerotated (as 1.0.23) + rearm flag
p=X+'/xnu/nmx_fb.cpp'
sub(p,'    if (head == 0 && (rotFlags & NMX_SCANOUT_ROT_MASK)) return kIOReturnUnsupported;    /* the CPU rotates those */',
'''    /* the CPU rotates those, unless NMXAccel hands over a surface the GPU already rotated into the panel's physical
       orientation (gfx-gpurot: NVMTL's scan-out companions, flag NMX_SCANOUT_PREROTATED) */
    if (head == 0 && (rotFlags & NMX_SCANOUT_ROT_MASK) && !(q->flags & NMX_SCANOUT_PREROTATED)) return kIOReturnUnsupported;''')
sub(p,'#define NMX_SCANOUT_ABI_VERSION 2u',r'''#define NMX_SCANOUT_ABI_VERSION 2u
#define NMX_SCANOUT_PREROTATED 0x100u   /* gfx-gpurot: q->flags, the surface is already in the panel's physical orientation */
#define NMX_SCANOUT_REARM      0x200u   /* gfx-gpurot 2: q->flags, no flip: clear the "direct scan-out off until restart" latch */''')
sub(p,r'''    if (!dev || !q || q->version < NMX_SCANOUT_ABI_VERSION || !q->md) return kIOReturnBadArgument;
    if (!nmxDirectEnabled()) return kIOReturnUnsupported;
    /* the CPU''',r'''    if (dev && q && q->version >= NMX_SCANOUT_ABI_VERSION && (q->flags & NMX_SCANOUT_REARM)) {
        if (!nmxDirectEnabled()) return kIOReturnUnsupported;
        const int was = nmx_fb_direct_rearm(dev);
        gNmxDirectLogs = 0;
        FBLOG("direct scan-out: head %d re-armed by NMXAccel (it was %s)", head, was ? "off" : "on");
        return kIOReturnSuccess;
    }
    if (!dev || !q || q->version < NMX_SCANOUT_ABI_VERSION || !q->md) return kIOReturnBadArgument;
    if (!nmxDirectEnabled()) return kIOReturnUnsupported;
    /* the CPU''')
# ---- nmx_port.h (both copies)
for p in (X+'/bsdcompat/include/nmxxnu/nmx_port.h', X+'/bsdcompat/include/nmx_port.h'):
    sub(p,'int nmx_fb_direct_home(void *dev, int head);',r'''int nmx_fb_direct_home(void *dev, int head);
int nmx_fb_direct_rearm(void *dev);     /* gfx-gpurot 2: clears direct_off; returns what it was */''')
# ---- bridge
p=X+'/override/src/nmx_fb_bridge.c'
sub(p,r'''    uint64_t last;                  /* direct_tick of its last flip */
};''',r'''    uint64_t last;                  /* direct_tick of its last flip */
    int persist;                    /* gfx-gpurot 2: its GGTT mapping is made once here (nmx_xe_fb_persist_hook), not per commit */
};
/*
 * gfx-gpurot 2: set by xe's module init (override/xe/nmx_xe_module.c). An imported scan-out buffer has no GGTT node of
 * its own, so every plane commit pinned it afresh (xe_fb_pin.c __xe_pin_fb_vma_ggtt: a new node and one PTE per 4 KiB
 * page, each found by xe_bo_addr walking the scatter list from its start - O(pages x runs), ~16 M steps for a
 * 4000-run 16 MB companion) and the unpin of the buffer it replaced cleared that many PTEs again: ~38 ms a flip, up to
 * >100 ms (the kFlipMaxNs latch). pin=1 maps the buffer into the GGTT once (linear walk), as bo->ggtt_node, which the
 * plane pin then reuses; pin=0 drops the ttm pin taken with it (the node goes with the buffer).
 */
int (*nmx_xe_fb_persist_hook)(struct drm_framebuffer *f, int pin);''')
sub(p,r'''    drm_framebuffer_put(f);             /* the file's list keeps it until drm_mode_rmfb (direct_forget) */
    e->used = 1;''',r'''    drm_framebuffer_put(f);             /* the file's list keeps it until drm_mode_rmfb (direct_forget) */
    {
        int pe = nmx_xe_fb_persist_hook != NULL ? nmx_xe_fb_persist_hook(f, 1) : ENOTSUP;
        e->persist = pe == 0;
        if (pe != 0 && fb->direct_made < 8)
            printf("NullMoth display: direct scan-out: surface 0x%x GGTT map not kept (%d): pinned per flip\n", r->surface_id, pe);
    }
    e->used = 1;''')
sub(p,r'''    if (e->used && e->fb_id != 0)
        drm_mode_rmfb(fb->client.dev, e->fb_id, fb->client.file);''',r'''    if (e->used && e->persist && e->dfb != NULL && nmx_xe_fb_persist_hook != NULL)
        (void)nmx_xe_fb_persist_hook(e->dfb, 0);
    if (e->used && e->fb_id != 0)
        drm_mode_rmfb(fb->client.dev, e->fb_id, fb->client.file);''')
sub(p,r'''    uint64_t t0 = (uint64_t)ktime_get_ns();
    int err = -drm_client_modeset_commit(&fb->client);
    uint64_t dt = (uint64_t)ktime_get_ns() - t0;
    if (err || dt > kFlipMaxNs) {''',r'''    uint64_t t0 = (uint64_t)ktime_get_ns();
    int err = -drm_client_modeset_commit(&fb->client);
    uint64_t dt = (uint64_t)ktime_get_ns() - t0;
    fb->direct_commits++;
    fb->direct_commit_ns += dt;
    if (dt > fb->direct_commit_max) fb->direct_commit_max = dt;
    if (fb->direct_commits == 1 || fb->direct_commits == 120 || fb->direct_commits == 7200)
        printf("NullMoth display: direct scan-out head %d: %llu commits, last %llu us, avg %llu us, max %llu us\n", head,
               (unsigned long long)fb->direct_commits, (unsigned long long)(dt / 1000),
               (unsigned long long)(fb->direct_commit_ns / fb->direct_commits / 1000), (unsigned long long)(fb->direct_commit_max / 1000));
    if (err || dt > kFlipMaxNs) {''')
sub(p,r'''    int direct_off;
    unsigned direct_made, direct_fail;''',r'''    int direct_off;
    unsigned direct_made, direct_fail;
    uint64_t direct_commits, direct_commit_ns, direct_commit_max;   /* gfx-gpurot 2 */''')
sub(p,r'''/* head's outputs back on their own buffer (NMXAccel turned direct scan-out off); 0 when they are there already */
int nmx_fb_direct_home(''',r'''/* gfx-gpurot 2: direct scan-out on again after a failed or slow commit turned it off (debug.nmxaccel_direct_rearm) */
int nmx_fb_direct_rearm(void *dev)
{
    struct nmx_fb *fb = fb_of(dev);
    int was;
    if (fb == NULL)
        return 0;
    mutex_lock(&fb->direct_lock);
    was = fb->direct_off;
    fb->direct_off = 0;
    fb->direct_fail = 0;
    fb->direct_commits = fb->direct_commit_ns = fb->direct_commit_max = 0;
    mutex_unlock(&fb->direct_lock);
    printf("NullMoth display: direct scan-out re-armed (was %s)\n", was ? "off" : "on");
    return was;
}

/* head's outputs back on their own buffer (NMXAccel turned direct scan-out off); 0 when they are there already */
int nmx_fb_direct_home(''')
# ---- xe module: the persist hook
p=X+'/override/xe/nmx_xe_module.c'
sub(p,'extern int (*nmx_xe_gpufreq_hook)(struct drm_device *dev, uint32_t freq[7]);        /* override/src/nmx_fb_bridge.c */',
'''extern int (*nmx_xe_gpufreq_hook)(struct drm_device *dev, uint32_t freq[7]);        /* override/src/nmx_fb_bridge.c */
extern int (*nmx_xe_fb_persist_hook)(struct drm_framebuffer *f, int pin);          /* override/src/nmx_fb_bridge.c */''')
sub(p,r'''static int nmx_xe_init(void)
{''',r'''/*
 * gfx-gpurot 2 (nmx_fb_bridge.c direct scan-out): an imported, page-scattered scan-out buffer mapped into the GGTT once,
 * uncached (display does not snoop), walking its scatter list linearly, and kept as bo->ggtt_node so every later plane
 * pin (xe_fb_pin.c __xe_pin_fb_vma_ggtt) reuses it and its unpin leaves it alone. pin=0 drops the ttm pin; the node is
 * removed when the buffer is destroyed (xe_ttm_bo_destroy).
 */
static int nmx_xe_fb_persist(struct drm_framebuffer *f, int pin)
{
    struct drm_gem_object *obj = f != NULL ? f->obj[0] : NULL;
    struct xe_bo *bo;
    struct xe_device *xe;
    struct xe_tile *tile;
    struct xe_ggtt *ggtt;
    struct xe_ggtt_node *node;
    struct xe_res_cursor cur;
    u64 x, size, flags;
    int ret;
    if (obj == NULL || f->dev == NULL || f->dev->driver == NULL || f->dev->driver->name == NULL || strcmp(f->dev->driver->name, "xe") != 0)
        return ENODEV;
    bo = gem_to_xe_bo(obj);
    xe = to_xe_device(f->dev);
    tile = xe_device_get_root_tile(xe);
    ggtt = tile->mem.ggtt;
    ret = -ttm_bo_reserve(&bo->ttm, false, false, NULL);
    if (ret)
        return ret;
    if (!pin) {
        if (bo->ttm.pin_count)
            ttm_bo_unpin(&bo->ttm);
        ttm_bo_unreserve(&bo->ttm);
        return 0;
    }
    if (bo->ggtt_node[tile->id] != NULL) {
        ttm_bo_unreserve(&bo->ttm);
        return EEXIST;
    }
    ret = -xe_bo_validate(bo, NULL, true);
    if (!ret && (xe_bo_is_vram(bo) || xe_bo_is_stolen(bo) || bo->ttm.ttm == NULL || xe_bo_sg(bo) == NULL))
        ret = ENOTSUP;
    if (ret) {
        ttm_bo_unreserve(&bo->ttm);
        return ret;
    }
    size = bo->size;
    xe_pm_runtime_get_noresume(xe);
    node = xe_ggtt_node_init(ggtt);
    if (IS_ERR(node)) {
        ret = (int)-PTR_ERR(node);
        goto out;
    }
    mutex_lock(&ggtt->lock);
    ret = -xe_ggtt_node_insert_locked(node, size, XE_PAGE_SIZE, 0);
    if (!ret) {
        /* the PTE bits besides the address, as the plane pin writes them (uncached PAT) */
        flags = ggtt->pt_ops->pte_encode_bo(bo, 0, xe->pat.idx[XE_CACHE_NONE]) ^ xe_bo_addr(bo, 0, XE_PAGE_SIZE);
        xe_res_first_sg(xe_bo_sg(bo), 0, size, &cur);
        for (x = 0; x < size; x += XE_PAGE_SIZE) {
            ggtt->pt_ops->ggtt_set_pte(ggtt, node->base.start + x, (xe_res_dma(&cur) & ~(u64)(XE_PAGE_SIZE - 1)) | flags);
            xe_res_next(&cur, XE_PAGE_SIZE);
        }
        bo->ggtt_node[tile->id] = node;
    }
    mutex_unlock(&ggtt->lock);
    if (ret)
        xe_ggtt_node_fini(node);
    else
        ttm_bo_pin(&bo->ttm);
out:
    xe_pm_runtime_put(xe);
    ttm_bo_unreserve(&bo->ttm);
    if (!ret)
        xe_device_l2_flush(xe);
    return ret;
}

static int nmx_xe_init(void)
{
    nmx_xe_fb_persist_hook = nmx_xe_fb_persist;''')
sub(p,'#include "xe_pm.h"',r'''#include "xe_pm.h"
#include "xe_ggtt.h"
#include "xe_res_cursor.h"
#include <drm/drm_framebuffer.h>
#include <drm/ttm/ttm_bo.h>''')
print('gpurot2 patched')

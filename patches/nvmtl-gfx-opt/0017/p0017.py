
import re,sys
p='/Users/chen/sbtest/rttwin/plugin/'
h=open(p+'NVMTLObjects.h').read()
anchor='@interface NVMTLTexture () { @public nvk_image _stTwin; BOOL _stTwinTried; } @end'
assert anchor in h
h=h.replace(anchor, anchor+'\n// gfx-opt 0017 render twin: an IOSurface host image (linear) drawn through an optimal-tiled scratch image (NVMTLObjects.m)\n@interface NVMTLRenderCommandEncoder () { @public nvk_image *_rtTwinSrc[NVMTL_NCOL]; nvk_image *_rtTwinDst[NVMTL_NCOL]; } @end')
open(p+'NVMTLObjects.h','w').write(h)
m=open(p+'NVMTLObjects.m').read()
helper=r'''
/* gfx-opt 0017: render twins. On Intel an IOSurface texture is a LINEAR image over the surface's own pages
   (nvmtl_surface_host_image), and Xe3 fills a linear colour attachment ~8x slower than an optimal-tiled one
   (vkb on X2: 6.7 vs 57 Gpix/s at 2048x2048, every memory type alike; mtlb: IOSurface 7.2 vs private 55).
   So a render pass on such a surface draws into an optimal-tiled scratch image of the same size and format:
   copied in from the surface when the pass loads it, copied back when the pass ends - all in the same command
   buffer, so what other processes and the CPU see is unchanged. The scratch is kept per surface (small LRU,
   retained by every command buffer that uses it). On: /var/db/nvmtl-rt-twin or NVMTL_RT_TWIN=1; NVMTL_RT_TWIN=0 off.
   Surfaces under NVMTL_RT_TWIN_MIN pixels (default 512x512) are left alone. */
@interface NVMTLRtTwin : NSObject { @public nvk_image _img; uint32_t _sid, _w, _h, _fmt; uint64_t _used; } @end
@implementation NVMTLRtTwin
- (void)dealloc { if (_img.img) nvmtl_vk_image_destroy(&_img); }
@end
static int nvmtl_rt_twin_on(void) {
    static int on = -1;
    if (on < 0) { const char *e = getenv("NVMTL_RT_TWIN");
        on = e && *e ? (e[0] != '0') : access("/var/db/nvmtl-rt-twin", F_OK) == 0;
        nvlog("gfx-opt 0017: render twins %s (IOSurface colour attachments drawn optimal-tiled, copied in/out; /var/db/nvmtl-rt-twin, NVMTL_RT_TWIN)", on ? "ON" : "off"); }
    return on;
}
static uint64_t nvmtl_rt_twin_min(void) {
    static long long v = -1; if (v < 0) { const char *e = getenv("NVMTL_RT_TWIN_MIN"); v = e && *e ? atoll(e) : 512 * 512; } return (uint64_t)v;
}
static unsigned long long g_rtt_made, g_rtt_used, g_rtt_fail;
static NVMTLRtTwin *nvmtl_rt_twin_get(uint32_t sid, const nvk_image *ri) {
    static NSMutableArray *cache; static uint64_t tick;
    @synchronized ([NVMTLRtTwin class]) {
        if (!cache) cache = [NSMutableArray new];
        tick++;
        for (NVMTLRtTwin *t in cache) if (t->_sid == sid && t->_w == ri->w && t->_h == ri->h && t->_fmt == ri->fmt) { t->_used = tick; g_rtt_used++; return t; }
        NVMTLRtTwin *t = [NVMTLRtTwin new];
        if (nvmtl_vk_image_create_typed(ri->w, ri->h, ri->fmt, ri->bpp, 0, 1, 0, 2, 1, &t->_img) || !t->_img.img) {
            g_rtt_fail++; if (g_rtt_fail <= 4) nvlog("gfx-opt 0017: render twin %ux%u VkFormat %u could not be made - the surface is drawn linear", ri->w, ri->h, ri->fmt);
            memset(&t->_img, 0, sizeof t->_img); return nil; }
        t->_sid = sid; t->_w = ri->w; t->_h = ri->h; t->_fmt = ri->fmt; t->_used = tick; g_rtt_made++;
        if (cache.count >= 6) { NSUInteger o = 0; for (NSUInteger k = 1; k < cache.count; k++) if (((NVMTLRtTwin *)cache[k])->_used < ((NVMTLRtTwin *)cache[o])->_used) o = k; [cache removeObjectAtIndex:o]; }
        [cache addObject:t];
        if (g_rtt_made <= 8 || !(g_rtt_made & (g_rtt_made - 1)))
            nvlog("gfx-opt 0017: render twin for surface %u %ux%u VkFormat %u (%llu made, %llu reused, %llu failed)", sid, ri->w, ri->h, ri->fmt, g_rtt_made, g_rtt_used, g_rtt_fail);
        return t;
    }
}
static void nvmtl_rt_twins_out(NVMTLRenderCommandEncoder *e) {
    for (int i = 0; i < NVMTL_NCOL; i++) {
        if (!e->_rtTwinSrc[i]) continue;
        nvk_image *s = e->_rtTwinSrc[i], *d = e->_rtTwinDst[i];
        if (nvmtl_vk_cmd_copy_image_sub(&e->_cb->_c, s, 0, 0, 0, 0, d, 0, 0, 0, 0, d->w, d->h)) {
            static int said; if (said++ < 4) nvlog("gfx-opt 0017: render twin copy back to the %ux%u surface FAILED - that pass is lost", d->w, d->h); }
        e->_rtTwinSrc[i] = e->_rtTwinDst[i] = NULL;
    }
}
'''
a='- (BOOL)nvmtlBuildPass:(MTLRenderPassDescriptor *)d {'
assert m.count(a)==1
m=m.replace(a, helper+a)
old='''        if (nvmtl_vk_cmd_attachment_view_n(&cb->_c, [t nvi], 0, t->_baseLevel + (uint32_t)ca.level, t->_baseSlice + zslice, NL, tvk, ta8, &_pass.colview[i], &cw, &ch)) return NO;
        _pass.col[i] = [t nvi];'''
assert m.count(old)==1
new='''        nvk_image *cimg = [t nvi];
        _rtTwinSrc[i] = _rtTwinDst[i] = NULL;
        { NVMTLTexture *rr = t->_parent ? t->_parent : t; nvk_image *ri = [rr nvi];
          if (rr->_hostOn && rr->_surf && nvmtl_rt_twin_on() && ri->mtl_type == 2 && ri->mips <= 1 && ri->layers <= 1 && NL == 1
              && t->_baseLevel + (uint32_t)ca.level == 0 && t->_baseSlice + zslice == 0 && !ta8 && tvk == ri->fmt
              && (uint64_t)ri->w * ri->h >= nvmtl_rt_twin_min()) {
              NVMTLRtTwin *tw = nvmtl_rt_twin_get((uint32_t)IOSurfaceGetID(rr->_surf), ri);
              if (tw && (!nvmtl_load_keeps(ca.loadAction) || !nvmtl_vk_cmd_copy_image_sub(&cb->_c, ri, 0, 0, 0, 0, &tw->_img, 0, 0, 0, 0, ri->w, ri->h))) {
                  [cb->_resources addObject:tw];
                  cimg = &tw->_img; _rtTwinSrc[i] = &tw->_img; _rtTwinDst[i] = ri; } } }
        if (nvmtl_vk_cmd_attachment_view_n(&cb->_c, cimg, 0, t->_baseLevel + (uint32_t)ca.level, t->_baseSlice + zslice, NL, tvk, ta8, &_pass.colview[i], &cw, &ch)) return NO;
        _pass.col[i] = cimg;'''
m=m.replace(old,new)
old2='    if (_begun) nvmtl_vk_cmd_end_render(&_cb->_c);\n    NSMutableDictionary *groups'
assert m.count(old2)==1
m=m.replace(old2,'    if (_begun) nvmtl_vk_cmd_end_render(&_cb->_c);\n    if (_begun) nvmtl_rt_twins_out(self);\n    NSMutableDictionary *groups')
old3='            if (nvmtl_vk_cmd_empty_pass(&_cb->_c, &_pass)) nvlog("encoder: apps2 empty pass FAILED — its clears and resolves are NOT applied");'
assert m.count(old3)==1
m=m.replace(old3, old3+'\n            nvmtl_rt_twins_out(self);')
open(p+'NVMTLObjects.m','w').write(m)
print('patched')


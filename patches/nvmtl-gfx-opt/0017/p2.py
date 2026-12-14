
p='/Users/chen/sbtest/rttwin/plugin/'
h=open(p+'NVMTLObjects.h').read()
old='@interface NVMTLRenderCommandEncoder () { @public nvk_image *_rtTwinSrc[NVMTL_NCOL]; nvk_image *_rtTwinDst[NVMTL_NCOL]; } @end'
assert old in h
h=h.replace(old,'@interface NVMTLRenderCommandEncoder () { @public nvk_image *_rtTwinSrc[NVMTL_NCOL]; nvk_image *_rtTwinDst[NVMTL_NCOL]; void *_rtTwinObj[NVMTL_NCOL]; BOOL _rtTwinLoad[NVMTL_NCOL]; BOOL _rtScSet, _rtFull; uint32_t _rtBB[4]; } @end')
open(p+'NVMTLObjects.h','w').write(h)
m=open(p+'NVMTLObjects.m').read()
# 1. twin object: validity fields
old='@interface NVMTLRtTwin : NSObject { @public nvk_image _img; uint32_t _sid, _w, _h, _fmt; uint64_t _used; } @end'
assert old in m
m=m.replace(old,'@interface NVMTLRtTwin : NSObject { @public nvk_image _img; uint32_t _sid, _w, _h, _fmt; uint64_t _used; uint64_t _validGen; uint32_t _validSeed; BOOL _valid; } @end')
# 2. generation map + bump, placed before nvmtl_surf_dirty
gen=r'''
/* gfx-opt 0017: per-surface write generation (this process): every GPU write NVMTL records on an IOSurface bumps it,
   so a render twin knows whether the surface changed since the twin was copied back (then it must be copied in again). */
static NSMutableDictionary *g_rtt_gen;
static int nvmtl_rt_twin_on(void);
static uint64_t nvmtl_rtt_gen(uint32_t sid, int bump) {
    @synchronized ([NSNumber class]) {
        if (!g_rtt_gen) g_rtt_gen = [NSMutableDictionary new];
        NSNumber *k = @(sid); uint64_t g = [g_rtt_gen[k] unsignedLongLongValue];
        if (bump) { g++; g_rtt_gen[k] = @(g); if (g_rtt_gen.count > 4096) [g_rtt_gen removeAllObjects]; }
        return g; }
}
'''
a='static void nvmtl_surf_dirty(NVMTLCommandBuffer *cb, NVMTLTexture *t) {'
assert m.count(a)==1
m=m.replace(a, gen+a)
old='''    if (!r->_surf) return;
    if (!cb->_surfDirty) cb->_surfDirty = [NSMutableSet new];'''
assert m.count(old)==1
m=m.replace(old,'''    if (!r->_surf) return;
    if (r->_hostOn && nvmtl_rt_twin_on()) (void)nvmtl_rtt_gen((uint32_t)IOSurfaceGetID(r->_surf), 1);
    if (!cb->_surfDirty) cb->_surfDirty = [NSMutableSet new];''')
# 3. keep-policy
old='static unsigned long long g_rtt_made, g_rtt_used, g_rtt_fail;'
assert old in m
m=m.replace(old, old+r'''
static unsigned long long g_rtt_in, g_rtt_skip, g_rtt_out_full, g_rtt_out_bb;
/* skipping the copy-in when the twin still matches the surface is only done where no OTHER process draws into the
   surfaces this one renders to (GPU writes do not move an IOSurface's seed): WindowServer. NVMTL_RT_TWIN_KEEP=1/0 overrides. */
static int nvmtl_rt_twin_keep(void) {
    static int k = -1;
    if (k < 0) { const char *e = getenv("NVMTL_RT_TWIN_KEEP"); const char *me = getprogname();
        k = e && *e ? e[0] != '0' : (me && !strcmp(me, "WindowServer")); }
    return k;
}''')
# 4. build pass: skip copy-in when valid
old='''              if (tw && (!nvmtl_load_keeps(ca.loadAction) || !nvmtl_vk_cmd_copy_image_sub(&cb->_c, ri, 0, 0, 0, 0, &tw->_img, 0, 0, 0, 0, ri->w, ri->h))) {
                  [cb->_resources addObject:tw];
                  cimg = &tw->_img; _rtTwinSrc[i] = &tw->_img; _rtTwinDst[i] = ri; } } }'''
assert m.count(old)==1
new='''              const uint32_t sid = (uint32_t)IOSurfaceGetID(rr->_surf);
              const int keeps = nvmtl_load_keeps(ca.loadAction);
              int skip = 0;
              if (tw && keeps && tw->_valid && nvmtl_rt_twin_keep() && tw->_validSeed == IOSurfaceGetSeed(rr->_surf)
                  && nvmtl_rtt_gen(sid, 0) == tw->_validGen + (i == 0 ? 1u : 0u)) skip = 1;
              if (tw) tw->_valid = NO;
              if (tw && (!keeps || skip || !nvmtl_vk_cmd_copy_image_sub(&cb->_c, ri, 0, 0, 0, 0, &tw->_img, 0, 0, 0, 0, ri->w, ri->h))) {
                  if (keeps) { if (skip) g_rtt_skip++; else g_rtt_in++; }
                  [cb->_resources addObject:tw];
                  cimg = &tw->_img; _rtTwinSrc[i] = &tw->_img; _rtTwinDst[i] = ri; _rtTwinObj[i] = (__bridge void *)tw; _rtTwinLoad[i] = keeps ? YES : NO; } } }'''
m=m.replace(old,new)
# 5. twins_out with bbox + validity
s=m.index('static void nvmtl_rt_twins_out(NVMTLRenderCommandEncoder *e) {')
e2=m.index('\n}\n', s)+3
m=m[:s]+r'''static void nvmtl_rt_twins_out(NVMTLRenderCommandEncoder *e) {
    for (int i = 0; i < NVMTL_NCOL; i++) {
        if (!e->_rtTwinSrc[i]) continue;
        nvk_image *s = e->_rtTwinSrc[i], *d = e->_rtTwinDst[i];
        NVMTLRtTwin *tw = (__bridge NVMTLRtTwin *)e->_rtTwinObj[i];
        uint32_t x = 0, y = 0, w = d->w, h = d->h;
        if (e->_rtTwinLoad[i] && e->_rtScSet && !e->_rtFull) {
            uint32_t x1 = e->_rtBB[2] < d->w ? e->_rtBB[2] : d->w, y1 = e->_rtBB[3] < d->h ? e->_rtBB[3] : d->h;
            x = e->_rtBB[0] < x1 ? e->_rtBB[0] : x1; y = e->_rtBB[1] < y1 ? e->_rtBB[1] : y1; w = x1 - x; h = y1 - y;
        }
        int bad = 0;
        if (w && h) bad = nvmtl_vk_cmd_copy_image_sub(&e->_cb->_c, s, 0, 0, x, y, d, 0, 0, x, y, w, h);
        if (bad) { static int said; if (said++ < 4) nvlog("gfx-opt 0017: render twin copy back to the %ux%u surface FAILED - that pass is lost", d->w, d->h); }
        if (w == d->w && h == d->h) g_rtt_out_full++; else g_rtt_out_bb++;
        if (tw && !bad && e->_rtTwinLoad[i] | (w == d->w && h == d->h)) {
            tw->_valid = YES; tw->_validGen = nvmtl_rtt_gen(tw->_sid, 0); tw->_validSeed = 0;
            /* the seed is read here, at record time: a CPU write lock taken from now on moves it */
            NVMTLTexture *unused = nil; (void)unused; }
        e->_rtTwinSrc[i] = e->_rtTwinDst[i] = NULL; e->_rtTwinObj[i] = NULL;
    }
    { static unsigned long long n; if (!(++n & 0x3ff)) nvlog("gfx-opt 0017: render twins: %llu made, %llu reused, copy-in %llu, copy-in skipped %llu, copy-out full %llu, scissor-box %llu", g_rtt_made, g_rtt_used, g_rtt_in, g_rtt_skip, g_rtt_out_full, g_rtt_out_bb); }
    e->_rtScSet = e->_rtFull = NO;
}
'''+m[e2:]
open(p+'NVMTLObjects.m','w').write(m)
print('ok')


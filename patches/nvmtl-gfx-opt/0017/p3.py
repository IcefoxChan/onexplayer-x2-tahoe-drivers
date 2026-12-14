
p='/Users/chen/sbtest/rttwin/plugin/'
h=open(p+'NVMTLObjects.h').read()
h=h.replace('uint64_t _validGen; uint32_t _validSeed; BOOL _valid; } @end','uint64_t _validGen; uint32_t _validSeed, _pendSeed; BOOL _valid; } @end')
open(p+'NVMTLObjects.h','w').write(h)
m=open(p+'NVMTLObjects.m').read()
m=m.replace('uint64_t _validGen; uint32_t _validSeed; BOOL _valid; } @end','uint64_t _validGen; uint32_t _validSeed, _pendSeed; BOOL _valid; } @end')
old='''        if (tw && !bad && e->_rtTwinLoad[i] | (w == d->w && h == d->h)) {
            tw->_valid = YES; tw->_validGen = nvmtl_rtt_gen(tw->_sid, 0); tw->_validSeed = 0;
            /* the seed is read here, at record time: a CPU write lock taken from now on moves it */
            NVMTLTexture *unused = nil; (void)unused; }'''
assert old in m
m=m.replace(old,'''        /* the twin now matches the surface: inside the box it was copied back, outside it the pass could not draw
           (scissor) and the twin held what the surface held (copied in, or still valid) */
        if (tw && !bad) { tw->_valid = YES; tw->_validGen = nvmtl_rtt_gen(tw->_sid, 0); tw->_validSeed = tw->_pendSeed; }''')
old='              if (tw) tw->_valid = NO;'
assert old in m
m=m.replace(old,'              if (tw) { tw->_valid = NO; tw->_pendSeed = IOSurfaceGetSeed(rr->_surf); }')
old='''            nvmtl_rt_twins_out(self);'''
assert m.count(old)==1
m=m.replace(old,'''            _rtFull = YES; nvmtl_rt_twins_out(self);''')
old='''- (void)setScissorRect:(MTLScissorRect)r {
    nvtrace("SC %lu %lu %lu %lu", (unsigned long)r.x, (unsigned long)r.y, (unsigned long)r.width, (unsigned long)r.height);'''
assert m.count(old)==1
m=m.replace(old, old+'''
    { const uint32_t x0 = (uint32_t)r.x, y0 = (uint32_t)r.y, x1 = (uint32_t)(r.x + r.width), y1 = (uint32_t)(r.y + r.height);
      if (!_rtScSet) { _rtScSet = YES; _rtFull = _begun; _rtBB[0] = x0; _rtBB[1] = y0; _rtBB[2] = x1; _rtBB[3] = y1; }
      else { if (x0 < _rtBB[0]) _rtBB[0] = x0; if (y0 < _rtBB[1]) _rtBB[1] = y0; if (x1 > _rtBB[2]) _rtBB[2] = x1; if (y1 > _rtBB[3]) _rtBB[3] = y1; } }''')
open(p+'NVMTLObjects.m','w').write(m)
print('ok')


p='/private/tmp/meow-build-gpurot/src-rot/kexts/NVRM/accel/nvrm-accel.cpp'
s=open(p).read()
def sub(a,b):
    global s; assert s.count(a)==1,(a[:70],s.count(a)); s=s.replace(a,b)
sub(r'''NVACCEL_CNT(nmxfb_panel_slow, gCntNmxPanelSlow, "NMXGPU panel: ordered frames that waited over 16 ms for the GPU");''',
r'''NVACCEL_CNT(nmxfb_panel_slow, gCntNmxPanelSlow, "NMXGPU panel: ordered frames that waited over 16 ms for the GPU");
/*
 * gfx-trails (1.0.20): ordered frames copy a surface ONCE, when its transaction's command buffers are published. Anything
 * written into that surface afterwards while it stays on the panel (work committed after the transaction's NMXPending,
 * a cursor-only update, late GPU write-back) never reached the panel until a later frame of the same surface replaced
 * those pixels: stale cursor-area tiles ("trails") that a window dragged over cleared. Settle: once the panel has been
 * idle for debug.nmxfb_settle_ms after an ordered copy (no newer transaction) and the surface still on it has everything
 * committed into it published, its sampled checksum is compared with the one taken at the copy; if it changed, it is
 * copied again (one full copy per idle period, never during motion; 0 = off). Counters say how often that happened.
 */
static int gNmxSettleMs = 40;
static SInt64 gCntNmxSettleChecks, gCntNmxSettleCopies;
SYSCTL_INT(_debug, OID_AUTO, nmxfb_settle_ms, CTLFLAG_RW | CTLFLAG_LOCKED, &gNmxSettleMs, 0,
           "gfx-trails: idle ms after an ordered panel frame before its surface is checked and re-copied if it changed (0 = off)");
NVACCEL_CNT(nmxfb_settle_checks, gCntNmxSettleChecks, "gfx-trails: idle panel surfaces checked after their ordered copy");
NVACCEL_CNT(nmxfb_settle_copies, gCntNmxSettleCopies, "gfx-trails: of those, surfaces that had changed after the copy (copied again)");''')
sub(r'''    sysctl_register_oid(&sysctl__debug_nmxfb_panel_ordered);''',
r'''    sysctl_register_oid(&sysctl__debug_nmxfb_panel_ordered);
    sysctl_register_oid(&sysctl__debug_nmxfb_settle_ms); sysctl_register_oid(&sysctl__debug_nmxfb_settle_checks);
    sysctl_register_oid(&sysctl__debug_nmxfb_settle_copies);''')
sub(r'''static void nmxPanelOrderedRun(void *p0, void *)
{''', r'''// gfx-trails: the idle re-check of the surface an ordered copy put on the panel (see debug.nmxfb_settle_ms)
struct NMXSettle { IOLock *lk; thread_call_t call; NVDisplayPipe *pipe; IOService *fb; unsigned head; IOSurface *s;
                   uint64_t sum, gen, armedGen; };
static NMXSettle gNmxSettle;
static volatile uint64_t gNmxSettleGen;   // bumped by every panel transaction: a newer frame cancels the pending check
static uint64_t nmxSettleSum(IOSurface *s, NVDisplayPipe *pipe)
{
    const unsigned long long W = s->getWidth(), H = s->getHeight(), P = s->getBytesPerRow();
    IOMemoryDescriptor *md = s->getMemoryDescriptor();
    if (!md || !W || !H || P < 4 * W || W > 16384 || H > 16384) return 0;
    const volatile unsigned *src = (const volatile unsigned *)pipe->iopMapSurface(s->getSurfaceID(), md, H * P);
    if (!src) return 0;
    uint64_t h = 1469598103934665603ull;
    const unsigned spr = (unsigned)(P / 4), words = (unsigned)W;
    for (unsigned y = 0; y < (unsigned)H; y += 2) {            // every other row, one word per 64-byte line
        const volatile unsigned *r = src + (unsigned long)y * spr;
        for (unsigned x = (y >> 1) & 15u; x < words; x += 16) h = (h ^ r[x]) * 1099511628211ull;
    }
    return h | 1;
}
static void nmxSettleDrop()   // gNmxSettle.lk held
{
    if (gNmxSettle.s) ((OSObject *)gNmxSettle.s)->release();
    if (gNmxSettle.pipe) gNmxSettle.pipe->release();
    gNmxSettle.s = nullptr; gNmxSettle.pipe = nullptr; gNmxSettle.fb = nullptr;
}
static void nmxSettleRun(thread_call_param_t, thread_call_param_t)
{
    if (!gNmxSettle.lk) return;
    IOLockLock(gNmxSettle.lk);
    IOSurface *s = gNmxSettle.s; NVDisplayPipe *pipe = gNmxSettle.pipe;
    const bool idle = s && pipe && gNmxSettle.gen == __atomic_load_n(&gNmxSettleGen, __ATOMIC_ACQUIRE) &&
                      gNmxBlobOrdered == 1 && nmxPublished(s) >= nmxSurfaceNumber(s, "NMXPending") &&
                      !__atomic_load_n(&gNmxPanelOrd[gNmxSettle.head].busy, __ATOMIC_ACQUIRE);
    if (idle) {
        OSAddAtomic64(1, &gCntNmxSettleChecks);
        const uint64_t now = nmxSettleSum(s, pipe);
        if (now && now != gNmxSettle.sum) {
            gNmxSettle.sum = now;
            if (gNmxFrontLock) IOLockLock(gNmxFrontLock);
            (void)pipe->iopCopySurface(gNmxSettle.fb, gNmxSettle.head, s);
            if (gNmxFrontLock) IOLockUnlock(gNmxFrontLock);
            const SInt64 n = OSAddAtomic64(1, &gCntNmxSettleCopies);
            if (n < 6 || n == 100 || n == 1000)
                ALOG("trails: panel surface 0x%x changed after its ordered copy (NMXPublished %llu) -- copied again (#%lld)",
                     s->getSurfaceID(), (unsigned long long)nmxPublished(s), (long long)n + 1);
        }
    }
    nmxSettleDrop();
    IOLockUnlock(gNmxSettle.lk);
}
// after an ordered copy of s (ready): remember it and check it again once the panel is idle
static void nmxSettleArm(NVDisplayPipe *pipe, IOService *fb, unsigned head, IOSurface *s, uint64_t gen)
{
    const int ms = gNmxSettleMs;
    if (ms <= 0 || head != 0) return;
    if (!gNmxSettle.lk && !(gNmxSettle.lk = IOLockAlloc())) return;
    if (!gNmxSettle.call && !(gNmxSettle.call = thread_call_allocate(nmxSettleRun, nullptr))) return;
    const uint64_t sum = nmxSettleSum(s, pipe);
    if (!sum) return;
    IOLockLock(gNmxSettle.lk);
    nmxSettleDrop();
    ((OSObject *)s)->retain(); pipe->retain();
    gNmxSettle.s = s; gNmxSettle.pipe = pipe; gNmxSettle.fb = fb; gNmxSettle.head = head; gNmxSettle.sum = sum; gNmxSettle.gen = gen;
    IOLockUnlock(gNmxSettle.lk);
    uint64_t d; clock_interval_to_deadline((unsigned)(ms < 1000 ? ms : 1000), kMillisecondScale, &d);
    thread_call_enter_delayed(gNmxSettle.call, d);   // re-armed by every frame: fires only after the last one
}
static void nmxPanelOrderedRun(void *p0, void *)
{''')
sub(r'''        if (!(gNmxGpuRot && nmxGpuRotFlip(e->fb, e->head, s, e->target)))   // gfx-gpurot: else the CPU copy
            (void)pipe->iopCopySurface(e->fb, e->head, s);
        if (gNmxFrontLock) IOLockUnlock(gNmxFrontLock);
    }''', r'''        if (!(gNmxGpuRot && nmxGpuRotFlip(e->fb, e->head, s, e->target)))   // gfx-gpurot: else the CPU copy
            (void)pipe->iopCopySurface(e->fb, e->head, s);
        if (gNmxFrontLock) IOLockUnlock(gNmxFrontLock);
        nmxSettleArm(pipe, e->fb, e->head, s, e->gen);   // gfx-trails
    }''')
sub(r'''struct NMXPanelOrdered { NVDisplayPipe *pipe; IOService *fb; unsigned head; IOSurface *s; volatile SInt32 busy; struct thread_call *call; uint64_t t0; uint64_t target; };''',
r'''struct NMXPanelOrdered { NVDisplayPipe *pipe; IOService *fb; unsigned head; IOSurface *s; volatile SInt32 busy; struct thread_call *call; uint64_t t0; uint64_t target; uint64_t gen; };''')
sub(r'''    e->pipe = pipe; e->fb = fb; e->head = head; e->s = s; e->t0 = mach_absolute_time(); e->target = nmxSurfaceNumber(s, "NMXPending");''',
r'''    e->pipe = pipe; e->fb = fb; e->head = head; e->s = s; e->t0 = mach_absolute_time(); e->target = nmxSurfaceNumber(s, "NMXPending");
    e->gen = __atomic_add_fetch(&gNmxSettleGen, 1, __ATOMIC_ACQ_REL);   // gfx-trails: cancels the idle check of the previous frame''')
open(p,'w').write(s); print('trails patched')

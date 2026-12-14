p='/private/tmp/meow-build-gpurot/src-rot/kexts/NVRM/accel/nvrm-accel.cpp'
s=open(p).read()
def sub(a,b):
    global s; assert s.count(a)==1,(a[:80],s.count(a)); s=s.replace(a,b)
sub(r'''struct NMXPanelOrdered { NVDisplayPipe *pipe; IOService *fb; unsigned head; IOSurface *s; volatile SInt32 busy; struct thread_call *call; uint64_t t0; uint64_t target; uint64_t gen; };''',
r'''struct NMXPanelOrdered { NVDisplayPipe *pipe; IOService *fb; unsigned head; IOSurface *s; volatile SInt32 busy; struct thread_call *call; uint64_t t0; uint64_t target; uint64_t gen;
                         bool early;                                          // gfx-pipe: current frame came through the mailbox
                         IOSurface *volatile ns; NVDisplayPipe *npipe; IOService *nfb; uint64_t nt0, ntarget, ngen; };   // gfx-pipe mailbox
/*
 * gfx-pipe (Accel 1.0.21): debug.nmxfb_early_complete=1 (with debug.nmxaccel_gpu_rotate=1). An ordered frame used to
 * complete its transaction only after the GPU published it AND its flip latched at vblank, and WindowServer renders its
 * next frame only after that: GPU wait (~8 ms) + flip (~5 ms) + WindowServer's own work in series, ~41 fps in Mission
 * Control on a 120 Hz panel (MeowXE3 1.0.24 measurement). Early: the transaction completes as soon as the frame is
 * queued (the family completes a transaction whose isTransactionComplete is true when performTransaction returns), and
 * a one-deep mailbox hands frames to the worker; a frame still queued when a newer one arrives is dropped (mailbox
 * present mode). Safe with the GPU-rotated path: the companion is written by the GPU in queue order and flipped only
 * when its NMXRotDone matches; the CPU-copy fallback takes a frame only when nothing newer is in flight in its surface.
 */
static int gNmxEarly = 0;
static SInt64 gCntNmxEarlyFrames, gCntNmxEarlyDrops, gCntNmxEarlySkips;
static IOLock *gNmxPQLock;
static bool nmxEarlyOn() { return gNmxEarly == 1 && gNmxGpuRot == 1; }''')
sub(r'''        if (gNmxPanelOrd[h].pipe == pipe && __atomic_load_n(&gNmxPanelOrd[h].busy, __ATOMIC_ACQUIRE)) return true;
    return false;
}''', r'''        if (gNmxPanelOrd[h].pipe == pipe && __atomic_load_n(&gNmxPanelOrd[h].busy, __ATOMIC_ACQUIRE) &&
            !(nmxEarlyOn() && gNmxPanelOrd[h].early)) return true;   // gfx-pipe: mailbox frames completed at queueing
    return false;
}
// gfx-pipe: the mailbox frame becomes the worker's current one
static bool nmxPanelPop(NMXPanelOrdered *e)
{
    if (!gNmxPQLock) return false;
    IOLockLock(gNmxPQLock);
    IOSurface *n = e->ns;
    if (n) { e->s = n; e->pipe = e->npipe; e->fb = e->nfb; e->t0 = e->nt0; e->target = e->ntarget; e->gen = e->ngen; e->early = true;
             e->ns = nullptr; e->npipe = nullptr; }
    IOLockUnlock(gNmxPQLock);
    return n != nullptr;
}''')
sub(r'''    NMXPanelOrdered *e = (NMXPanelOrdered *)p0;
    IOSurface *s = e->s; NVDisplayPipe *pipe = e->pipe;''', r'''    NMXPanelOrdered *e = (NMXPanelOrdered *)p0;
again:
    if (!e->s) {   // gfx-pipe: a mailbox frame, or nothing left to do
        if (!nmxPanelPop(e)) {
            __atomic_store_n(&e->busy, 0, __ATOMIC_RELEASE);
            if (e->ns && OSCompareAndSwap(0, 1, (volatile UInt32 *)&e->busy)) goto again;
            return;
        }
    }
    IOSurface *s = e->s; NVDisplayPipe *pipe = e->pipe;''')
sub(r'''        if (!(gNmxGpuRot && nmxGpuRotFlip(e->fb, e->head, s, e->target)))   // gfx-gpurot: else the CPU copy
            (void)pipe->iopCopySurface(e->fb, e->head, s);
        if (gNmxFrontLock) IOLockUnlock(gNmxFrontLock);''', r'''        if (!(gNmxGpuRot && nmxGpuRotFlip(e->fb, e->head, s, e->target))) {   // gfx-gpurot: else the CPU copy
            // gfx-pipe: WindowServer may already be drawing a later frame into a mailbox frame's surface: copy it only
            // when nothing is in flight in it
            if (!e->early || nmxPublished(s) >= nmxSurfaceNumber(s, "NMXPending")) (void)pipe->iopCopySurface(e->fb, e->head, s);
            else OSAddAtomic64(1, &gCntNmxEarlySkips);
        }
        if (gNmxFrontLock) IOLockUnlock(gNmxFrontLock);''')
sub(r'''    OSAddAtomic64(1, &gCntNmxPanelOrdered);
    ((OSObject *)s)->release();
    __atomic_store_n(&e->busy, 0, __ATOMIC_RELEASE);
    _ZN18IOAccelDisplayPipe26signalTransactionInterruptEPv(pipe, nullptr);
    pipe->release();
}''', r'''    OSAddAtomic64(1, &gCntNmxPanelOrdered);
    ((OSObject *)s)->release();
    if (e->early) {   // gfx-pipe: its transaction completed when it was queued; take the next mailbox frame
        e->early = false;
        OSAddAtomic64(1, &gCntNmxEarlyFrames);
        pipe->release();
        goto again;
    }
    __atomic_store_n(&e->busy, 0, __ATOMIC_RELEASE);
    _ZN18IOAccelDisplayPipe26signalTransactionInterruptEPv(pipe, nullptr);
    pipe->release();
}''')
sub(r'''    NMXPanelOrdered *e = &gNmxPanelOrd[head];
    // the family sends a pipe's next transaction only after the last one completed; wait out a stray overlap''', r'''    NMXPanelOrdered *e = &gNmxPanelOrd[head];
    if (nmxEarlyOn()) {   // gfx-pipe: queue it in the mailbox; the transaction completes now
        if (!gNmxPQLock && !(gNmxPQLock = IOLockAlloc())) return false;
        if (!e->call) e->call = thread_call_allocate(nmxPanelOrderedRun, e);
        if (!e->call) return false;
        ((OSObject *)s)->retain(); pipe->retain();
        const uint64_t tgt = nmxSurfaceNumber(s, "NMXPending");
        const uint64_t gen = __atomic_add_fetch(&gNmxSettleGen, 1, __ATOMIC_ACQ_REL);
        nmxGpuRotNote(fb, head, s);
        IOLockLock(gNmxPQLock);
        IOSurface *old = e->ns; NVDisplayPipe *oldp = e->npipe;
        e->npipe = pipe; e->nfb = fb; e->nt0 = mach_absolute_time(); e->ntarget = tgt; e->ngen = gen; e->head = head;
        e->ns = s;
        IOLockUnlock(gNmxPQLock);
        if (old) { ((OSObject *)old)->release(); if (oldp) oldp->release(); OSAddAtomic64(1, &gCntNmxEarlyDrops); }
        if (OSCompareAndSwap(0, 1, (volatile UInt32 *)&e->busy)) thread_call_enter(e->call);
        return true;
    }
    // the family sends a pipe's next transaction only after the last one completed; wait out a stray overlap''')
sub(r'''NVACCEL_CNT(nmxfb_settle_checks,''', r'''SYSCTL_INT(_debug, OID_AUTO, nmxfb_early_complete, CTLFLAG_RW | CTLFLAG_LOCKED, &gNmxEarly, 0,
           "gfx-pipe: 1 = with debug.nmxaccel_gpu_rotate=1, panel transactions complete when queued (mailbox), not after the flip");
NVACCEL_CNT(nmxfb_early_frames, gCntNmxEarlyFrames, "gfx-pipe: mailbox frames put on the panel");
NVACCEL_CNT(nmxfb_early_drops,  gCntNmxEarlyDrops,  "gfx-pipe: mailbox frames replaced by a newer one before the panel took them");
NVACCEL_CNT(nmxfb_early_skips,  gCntNmxEarlySkips,  "gfx-pipe: mailbox frames not copied (a later frame was in flight in the surface)");
NVACCEL_CNT(nmxfb_settle_checks,''')
sub(r'''sysctl_register_oid(&sysctl__debug_nmxfb_settle_verify);''', r'''sysctl_register_oid(&sysctl__debug_nmxfb_settle_verify);
    sysctl_register_oid(&sysctl__debug_nmxfb_early_complete); sysctl_register_oid(&sysctl__debug_nmxfb_early_frames);
    sysctl_register_oid(&sysctl__debug_nmxfb_early_drops); sysctl_register_oid(&sysctl__debug_nmxfb_early_skips);''')
open(p,'w').write(s); print('pipe patched')

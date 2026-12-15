# pacc126.py: MeowXE3Accel 1.0.26 = 1.0.25 + drop tracer reader/records (needs MeowXE3 >= 1.0.37; older: sysctls ENXIO, no records)
import sys
p = sys.argv[1]; s = open(p).read()
def rep(s, a, b):
    assert s.count(a) == 1, ('anchor', a[:80], s.count(a))
    return s.replace(a, b)
BLK = r'''/*
 * MeowXE3Accel 1.0.26 drop tracer (MeowXE3 1.0.37 owns the ring, see nmx_kext.cpp). Records from here: 20 panel
 * transaction from WindowServer (a = NMXPending target, b = surface id), 21 frame published / ready (a = ns waited for
 * the GPU since the transaction), 24 not published (skipped), 22 / 23 gpurot direct flip start / end (a = flush us<<32 |
 * flip us, b = IOReturn), 25 transaction waited for the previous one (a = ms). Marks: debug.nmxtrace_mark (anyone may
 * write; type 30 + bits 56-61, a = low 56 bits) - NVMTL 0026 writes frame commits (30) and completions (31).
 *   debug.nmxtrace        1 = recording (default), 0 = off (persist: /etc/meowxe3-gfx.conf debug.nmxtrace=0)
 *   debug.nmxtrace_ring   header + the 16384-record ring (read with ~/sbtest/trace/nmxdrops)
 *   debug.nmxtrace_drops  header + the 16 drop snapshots
 */
typedef void (*NmxTrFn)(unsigned int, unsigned long long, unsigned int);
static NmxTrFn volatile gNmxTrFn;
static volatile SInt32 gNmxTrBindTries;
static inline void ATR(unsigned t, unsigned long long a, unsigned b) { NmxTrFn f = gNmxTrFn; if (f) f(t, a, b); }
static void nmxTrBind(IOService *fb)
{
    if (gNmxTrFn || !fb || OSIncrementAtomic(&gNmxTrBindTries) >= 8) return;
    static const OSSymbol *sym;
    if (!sym) sym = OSSymbol::withCStringNoCopy("nmxTraceFn");
    void *p = nullptr;
    if (sym && fb->callPlatformFunction(sym, false, &p, nullptr, nullptr, nullptr) == kIOReturnSuccess && p) gNmxTrFn = (NmxTrFn)p;
}
static IOReturn nmxTrRead(int which, void *buf, uint64_t *len)
{
    IOService *fb = nmxGfxFb();
    if (!fb) return kIOReturnNotReady;
    nmxTrBind(fb);
    static const OSSymbol *sym;
    if (!sym) sym = OSSymbol::withCStringNoCopy("nmxTraceRead");
    return sym ? fb->callPlatformFunction(sym, false, (void *)(uintptr_t)which, buf, len, nullptr) : kIOReturnNoMemory;
}
static int gNmxTrWant = 1;
static int nmxtrace_sysctl(struct sysctl_oid *oidp, void *, int, struct sysctl_req *req)
{
    int v = gNmxTrWant;
    const int err = sysctl_handle_int(oidp, &v, 0, req);
    if (err || !req->newptr) return err;
    if (v != 0 && v != 1) return EINVAL;
    gNmxTrWant = v;
    return nmxTrRead(v ? 2 : 3, nullptr, nullptr) == kIOReturnSuccess ? 0 : ENXIO;
}
static int nmxtrace_read_sysctl(struct sysctl_oid *oidp, void *, int arg2, struct sysctl_req *req)
{
    if (req->newptr) return EPERM;
    uint64_t len = 0;
    (void)nmxTrRead(arg2, nullptr, &len);
    if (len == 0 || len > (8u << 20)) return ENXIO;
    void *b = IOMalloc((vm_size_t)len);
    if (!b) return ENOMEM;
    uint64_t l2 = len;
    int err = nmxTrRead(arg2, b, &l2) == kIOReturnSuccess ? SYSCTL_OUT(req, b, (size_t)l2) : ENXIO;
    IOFree(b, (vm_size_t)len);
    return err;
}
static int nmxtrace_mark_sysctl(struct sysctl_oid *oidp, void *, int, struct sysctl_req *req)
{
    long long v = 0;
    const int err = sysctl_handle_quad(oidp, &v, 0, req);
    if (err || !req->newptr) return err;
    if (!gNmxTrFn) nmxTrBind(gNmxGfxFb);
    ATR(30u + (unsigned)(((unsigned long long)v >> 56) & 0x3f), (unsigned long long)v & 0x00ffffffffffffffull, 0);
    return 0;
}
SYSCTL_PROC(_debug, OID_AUTO, nmxtrace, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, nmxtrace_sysctl, "I",
            "drop tracer: 1 = recording (default), 0 = off");
SYSCTL_PROC(_debug, OID_AUTO, nmxtrace_ring, CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED, nullptr, 0, nmxtrace_read_sysctl, "S",
            "drop tracer: header + event ring");
SYSCTL_PROC(_debug, OID_AUTO, nmxtrace_drops, CTLTYPE_OPAQUE | CTLFLAG_RD | CTLFLAG_LOCKED, nullptr, 1, nmxtrace_read_sysctl, "S",
            "drop tracer: header + drop snapshots");
SYSCTL_PROC(_debug, OID_AUTO, nmxtrace_mark, CTLTYPE_QUAD | CTLFLAG_RW | CTLFLAG_ANYBODY | CTLFLAG_LOCKED, nullptr, 0, nmxtrace_mark_sysctl, "Q",
            "drop tracer: write a mark (type 30 + bits 56-61)");
'''
s = rep(s, 'static int nmxfb_async_flip_sysctl(struct sysctl_oid *oidp, void *, int, struct sysctl_req *req)\n', BLK + 'static int nmxfb_async_flip_sysctl(struct sysctl_oid *oidp, void *, int, struct sysctl_req *req)\n')
s = rep(s, '    sysctl_register_oid(&sysctl__debug_nmxgpu_sample_ms); sysctl_register_oid(&sysctl__debug_nmxgpu_freq);\n',
        '    sysctl_register_oid(&sysctl__debug_nmxgpu_sample_ms); sysctl_register_oid(&sysctl__debug_nmxgpu_freq);\n'
        '    sysctl_register_oid(&sysctl__debug_nmxtrace); sysctl_register_oid(&sysctl__debug_nmxtrace_ring);   // 1.0.26\n'
        '    sysctl_register_oid(&sysctl__debug_nmxtrace_drops); sysctl_register_oid(&sysctl__debug_nmxtrace_mark);\n')
# gpurot flip
s = rep(s, '    nmxGfxPush();   // 1.0.24 gfx-async\n', '    nmxGfxPush();   // 1.0.24 gfx-async\n    if (!gNmxTrFn) nmxTrBind(fb);   // 1.0.26\n')
s = rep(s, '    const uint64_t t0 = mach_absolute_time();\n    // display reads through an uncached PAT',
        '    const uint64_t t0 = mach_absolute_time();\n    ATR(22, done, c->id);   // 1.0.26\n    // display reads through an uncached PAT')
s = rep(s, '    const uint64_t t2 = mach_absolute_time();\n    const bool ok = rr == kIOReturnSuccess;\n',
        '    const uint64_t t2 = mach_absolute_time();\n    ATR(23, (((t1 - t0) / 1000) << 32) | ((t2 - t1) / 1000), (unsigned)rr);   // 1.0.26\n    const bool ok = rr == kIOReturnSuccess;\n')
# panel ordered consumer: published / skipped
s = rep(s, '''    e->s = nullptr;
    if (waitedNs > kNmxPanelPollUs * 1000ull / 2) {''', '''    e->s = nullptr;
    ATR(ready ? 21 : 24, waitedNs, s->getSurfaceID());   // 1.0.26
    if (waitedNs > kNmxPanelPollUs * 1000ull / 2) {''')
# transaction
s = rep(s, '''    for (unsigned i = 0; i < 200 && __atomic_load_n(&e->busy, __ATOMIC_ACQUIRE); i++) IOSleep(1);
    if (__atomic_load_n(&e->busy, __ATOMIC_ACQUIRE)) return false;
    if (!e->call) e->call = thread_call_allocate(nmxPanelOrderedRun, e);''', '''    unsigned nmxBusyMs = 0;
    for (unsigned i = 0; i < 200 && __atomic_load_n(&e->busy, __ATOMIC_ACQUIRE); i++) { IOSleep(1); nmxBusyMs++; }
    if (nmxBusyMs) ATR(25, nmxBusyMs, s->getSurfaceID());   // 1.0.26
    if (__atomic_load_n(&e->busy, __ATOMIC_ACQUIRE)) return false;
    if (!e->call) e->call = thread_call_allocate(nmxPanelOrderedRun, e);''')
s = rep(s, '''    e->pipe = pipe; e->fb = fb; e->head = head; e->s = s; e->t0 = mach_absolute_time(); e->target = nmxSurfaceNumber(s, "NMXPending");
''', '''    e->pipe = pipe; e->fb = fb; e->head = head; e->s = s; e->t0 = mach_absolute_time(); e->target = nmxSurfaceNumber(s, "NMXPending");
    ATR(20, e->target, s->getSurfaceID());   // 1.0.26
''')
open(p, 'w').write(s)
print('pacc126 applied')

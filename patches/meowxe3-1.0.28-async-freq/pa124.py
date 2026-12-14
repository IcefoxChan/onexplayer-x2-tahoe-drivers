
# pa124.py: MeowXE3Accel 1.0.24 = 1.0.23 + gfx-async switch/counters + gfx-freq sysctls (both live in MeowXE3 1.0.28, nmxGfxStats)
import os, shutil, sys
G = '/private/tmp/meow-build-gpurot'
S = G + '/src-as/kexts/NVRM/accel/nvrm-accel.cpp'
s = open(G + '/src-tr/kexts/NVRM/accel/nvrm-accel.cpp').read()
def once(a, b):
    global s
    n = s.count(a)
    if n != 1: sys.exit('anchor x%d: %r' % (n, a[:80]))
    s = s.replace(a, b, 1)
BLOCK = r'''/*
 * MeowXE3Accel 1.0.24: gfx-async and gfx-freq switches and counters. Both live in MeowXE3 1.0.28 and are reached through
 * the panel framebuffer's platform function nmxGfxStats (older MeowXE3: kIOReturnUnsupported, the sysctls read -1).
 *   debug.nmxfb_async_flip     1 = the panel's direct flips are nonblocking page flips (the transaction completes when the
 *                              flip is queued; the next flip waits for this one's vertical blank), 0 = blocking (default)
 *   debug.nmxfb_async_*        counters: flips, fallbacks, waits / wait_us (waiting for the previous flip), submit_us,
 *                              timeouts, wait_max_us, last_err, offs (turned off after 3 errors), state
 *   debug.nmxgpu_*             render GT clock / RC6, sampled every debug.nmxgpu_sample_ms (10) ms, last ~1 s window
 */
struct NmxGfxStats { uint32_t version; int32_t setAsync; int32_t setSampleMs; uint32_t n; uint64_t v[40]; };
static IOService *volatile gNmxGfxFb;
static const OSSymbol *gSymGfxStats;
static int gNmxAsyncWant = 0, gNmxAsyncPushed = 0;
static IOService *nmxGfxFb(void)
{
    if (gNmxGfxFb) return gNmxGfxFb;
    OSDictionary *m = IOService::serviceMatching("NMXIntelGPUFB");
    IOService *f = m ? IOService::waitForMatchingService(m, 1000000ull) : nullptr;
    if (m) m->release();
    if (f && !OSCompareAndSwapPtr(nullptr, f, (void *volatile *)&gNmxGfxFb)) f->release();
    return gNmxGfxFb;
}
static IOReturn nmxGfxQuery(NmxGfxStats *q, int setAsync, int setSample)
{
    for (unsigned i = 0; i < sizeof *q; i++) ((volatile unsigned char *)q)[i] = 0;
    q->version = 1; q->setAsync = setAsync; q->setSampleMs = setSample;
    IOService *fb = nmxGfxFb();
    if (!fb) return kIOReturnNotReady;
    if (!gSymGfxStats) gSymGfxStats = OSSymbol::withCStringNoCopy("nmxGfxStats");
    return gSymGfxStats ? fb->callPlatformFunction(gSymGfxStats, false, q, nullptr, nullptr, nullptr) : kIOReturnNoMemory;
}
static void nmxGfxPush(void)   // the frame path: hand a changed switch to MeowXE3
{
    if (gNmxAsyncWant == gNmxAsyncPushed) return;
    NmxGfxStats q;
    const int want = gNmxAsyncWant;
    if (nmxGfxQuery(&q, want, -1) == kIOReturnSuccess) gNmxAsyncPushed = want;
}
static int nmxfb_async_flip_sysctl(struct sysctl_oid *oidp, void *, int, struct sysctl_req *req)
{
    int v = gNmxAsyncWant;
    const int err = sysctl_handle_int(oidp, &v, 0, req);
    if (err || !req->newptr) return err;
    if (v != 0 && v != 1) return EINVAL;
    gNmxAsyncWant = v;
    NmxGfxStats q;
    if (nmxGfxQuery(&q, v, -1) == kIOReturnSuccess) gNmxAsyncPushed = v;
    ALOG("gfx-async: nonblocking panel flips %s (debug.nmxfb_async_flip)", v ? "ON" : "off");
    return 0;
}
// arg2: index into NmxGfxStats.v; -1 when MeowXE3 has no nmxGfxStats
static int nmxgfx_q_sysctl(struct sysctl_oid *oidp, void *, int arg2, struct sysctl_req *req)
{
    NmxGfxStats q;
    long long v = -1;
    if (nmxGfxQuery(&q, -1, -1) == kIOReturnSuccess && arg2 >= 0 && arg2 < 40 && (unsigned)arg2 < q.n) v = (long long)q.v[arg2];
    return sysctl_handle_quad(oidp, &v, 0, req);
}
static int nmxgpu_sample_ms_sysctl(struct sysctl_oid *oidp, void *, int, struct sysctl_req *req)
{
    NmxGfxStats q;
    int v = nmxGfxQuery(&q, -1, -1) == kIOReturnSuccess ? (int)q.v[10] : -1;
    const int err = sysctl_handle_int(oidp, &v, 0, req);
    if (err || !req->newptr) return err;
    if (v < 0 || v > 1000) return EINVAL;
    return nmxGfxQuery(&q, -1, v) == kIOReturnSuccess ? 0 : ENXIO;
}
static int nmxgpu_freq_sysctl(struct sysctl_oid *oidp, void *, int, struct sysctl_req *req)
{
    NmxGfxStats q;
    char b[512];
    if (nmxGfxQuery(&q, -1, -1) != kIOReturnSuccess || q.n < 39) strlcpy(b, "n/a (MeowXE3 < 1.0.28)", sizeof b);
    else {
        const uint64_t *p = &q.v[16];
        snprintf(b, sizeof b, "now %llu MHz (rc state %llu) | last %llu ms, %llu samples @ %llu ms: awake %llu.%llu%%, clock awake avg %llu min %llu max %llu MHz, "
                 "avg incl. RC6 %llu MHz, RC6 %llu.%llu%% (counter) %llu.%llu%% (sampled) | awake clock histogram <600:%llu 600-1000:%llu 1000-1400:%llu "
                 "1400-1800:%llu 1800-2200:%llu >=2200:%llu | RP0 %llu RPe %llu RPn %llu, requested %llu MHz (5 s report) | samples %llu errors %llu",
                 q.v[11], q.v[12], p[0], p[1], q.v[10], p[1] ? p[2] * 1000 / p[1] / 10 : 0, p[1] ? p[2] * 1000 / p[1] % 10 : 0, p[3], p[6], p[5], p[4],
                 p[7] / 10, p[7] % 10, p[8] / 10, p[8] % 10, p[9], p[10], p[11], p[12], p[13], p[14], q.v[36], q.v[37], q.v[38], q.v[33], q.v[13], q.v[14]);
    }
    return sysctl_handle_string(oidp, b, sizeof b, req);
}
SYSCTL_PROC(_debug, OID_AUTO, nmxfb_async_flip, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, nmxfb_async_flip_sysctl, "I",
            "gfx-async: 1 = nonblocking page flips of the panel's direct scan-out (MeowXE3 >= 1.0.28), 0 = blocking (default)");
#define NMXGFX_Q(name, idx, desc) SYSCTL_PROC(_debug, OID_AUTO, name, CTLTYPE_QUAD | CTLFLAG_RD | CTLFLAG_LOCKED, nullptr, idx, nmxgfx_q_sysctl, "Q", desc)
NMXGFX_Q(nmxfb_async_flips, 0, "gfx-async: nonblocking direct flips queued");
NMXGFX_Q(nmxfb_async_fallbacks, 1, "gfx-async: frames that took the blocking commit while on");
NMXGFX_Q(nmxfb_async_waits, 2, "gfx-async: flips that waited for the previous flip's vertical blank");
NMXGFX_Q(nmxfb_async_wait_us, 3, "gfx-async: total us waiting for the previous flip");
NMXGFX_Q(nmxfb_async_submit_us, 4, "gfx-async: total us building and queueing the nonblocking commits");
NMXGFX_Q(nmxfb_async_timeouts, 5, "gfx-async: previous flips not latched within 100 ms");
NMXGFX_Q(nmxfb_async_wait_max_us, 6, "gfx-async: longest wait for a previous flip (us)");
NMXGFX_Q(nmxfb_async_last_err, 7, "gfx-async: last error of a nonblocking flip");
NMXGFX_Q(nmxfb_async_offs, 8, "gfx-async: times it turned itself off (3 errors in a row)");
NMXGFX_Q(nmxfb_async_state, 9, "gfx-async: MeowXE3's switch as it is now");
NMXGFX_Q(nmxgpu_act_mhz, 11, "gfx-freq: render GT clock at the last sample (0 = RC6)");
NMXGFX_Q(nmxgpu_samples, 13, "gfx-freq: samples taken");
NMXGFX_Q(nmxgpu_awake_samples, 18, "gfx-freq: last window: samples with the GT awake");
NMXGFX_Q(nmxgpu_busy_mhz, 19, "gfx-freq: last window: mean clock while awake (MHz)");
NMXGFX_Q(nmxgpu_avg_mhz, 20, "gfx-freq: last window: mean clock over all samples, RC6 = 0 (MHz)");
NMXGFX_Q(nmxgpu_max_mhz, 21, "gfx-freq: last window: highest clock (MHz)");
NMXGFX_Q(nmxgpu_rc6_permille, 23, "gfx-freq: last window: RC6 residency from the hardware counter (per mille)");
NMXGFX_Q(nmxgpu_c6_sampled_permille, 24, "gfx-freq: last window: samples that found the GT in C6 (per mille)");
SYSCTL_PROC(_debug, OID_AUTO, nmxgpu_sample_ms, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, nmxgpu_sample_ms_sysctl, "I",
            "gfx-freq: sampling period in ms (0 = off, default 10)");
SYSCTL_PROC(_debug, OID_AUTO, nmxgpu_freq, CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED, nullptr, 0, nmxgpu_freq_sysctl, "A",
            "gfx-freq: summary of the last ~1 s window");
static void nmxGfxRegister(void)
{
    sysctl_register_oid(&sysctl__debug_nmxfb_async_flip);
    sysctl_register_oid(&sysctl__debug_nmxfb_async_flips); sysctl_register_oid(&sysctl__debug_nmxfb_async_fallbacks);
    sysctl_register_oid(&sysctl__debug_nmxfb_async_waits); sysctl_register_oid(&sysctl__debug_nmxfb_async_wait_us);
    sysctl_register_oid(&sysctl__debug_nmxfb_async_submit_us); sysctl_register_oid(&sysctl__debug_nmxfb_async_timeouts);
    sysctl_register_oid(&sysctl__debug_nmxfb_async_wait_max_us); sysctl_register_oid(&sysctl__debug_nmxfb_async_last_err);
    sysctl_register_oid(&sysctl__debug_nmxfb_async_offs); sysctl_register_oid(&sysctl__debug_nmxfb_async_state);
    sysctl_register_oid(&sysctl__debug_nmxgpu_act_mhz); sysctl_register_oid(&sysctl__debug_nmxgpu_samples);
    sysctl_register_oid(&sysctl__debug_nmxgpu_awake_samples); sysctl_register_oid(&sysctl__debug_nmxgpu_busy_mhz);
    sysctl_register_oid(&sysctl__debug_nmxgpu_avg_mhz); sysctl_register_oid(&sysctl__debug_nmxgpu_max_mhz);
    sysctl_register_oid(&sysctl__debug_nmxgpu_rc6_permille); sysctl_register_oid(&sysctl__debug_nmxgpu_c6_sampled_permille);
    sysctl_register_oid(&sysctl__debug_nmxgpu_sample_ms); sysctl_register_oid(&sysctl__debug_nmxgpu_freq);
}
// the frame is published (nmxPanelOrderedRun): scan its companion out; false = copy it as before
static bool nmxGpuRotFlip('''
once('// the frame is published (nmxPanelOrderedRun): scan its companion out; false = copy it as before\nstatic bool nmxGpuRotFlip(', BLOCK)
once('''    if (!a || head != 0 || !gNmxRotLock || !fb->getProperty("NMXDirectScanout") || !fb->metaCast("NMXIntelGPUFB")) return false;
    if (OSCompareAndSwap(1, 0, &gNmxDirectRearmReq)) {''', '''    if (!a || head != 0 || !gNmxRotLock || !fb->getProperty("NMXDirectScanout") || !fb->metaCast("NMXIntelGPUFB")) return false;
    if (!gNmxGfxFb) { fb->retain(); if (!OSCompareAndSwapPtr(nullptr, fb, (void *volatile *)&gNmxGfxFb)) fb->release(); }
    nmxGfxPush();   // 1.0.24 gfx-async
    if (OSCompareAndSwap(1, 0, &gNmxDirectRearmReq)) {''')
once('''        sysctl_register_oid(&sysctl__debug_nmxaccel_gpu_rotate_flush_us); sysctl_register_oid(&sysctl__debug_nmxaccel_gpu_rotate_flip_us);
''', '''        sysctl_register_oid(&sysctl__debug_nmxaccel_gpu_rotate_flush_us); sysctl_register_oid(&sysctl__debug_nmxaccel_gpu_rotate_flip_us);
        nmxGfxRegister();   // 1.0.24
''')
open(S, 'w').write(s)
print('pa124 applied')

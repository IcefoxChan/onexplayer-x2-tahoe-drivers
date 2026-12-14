p='/private/tmp/meow-build-gpurot/src-rot/kexts/NVRM/accel/nvrm-accel.cpp'
s=open(p).read()
def sub(a,b):
    global s; assert s.count(a)==1,(a[:70],s.count(a)); s=s.replace(a,b)
sub('''#define NMX_SCANOUT_PREROTATED 0x100u   // NMXScanoutSurface.flags: already in the panel's physical orientation (MeowXE3 gfx-gpurot)
#endif''','''#define NMX_SCANOUT_PREROTATED 0x100u   // NMXScanoutSurface.flags: already in the panel's physical orientation (MeowXE3 gfx-gpurot)
#endif
#ifndef NMX_SCANOUT_REARM
#define NMX_SCANOUT_REARM 0x200u        // NMXScanoutSurface.flags: no flip, clear NMXGPU's "direct scan-out off until restart" latch (1.0.24)
#endif
static volatile SInt32 gNmxDirectRearmReq = 0;   // gfx-gpurot 2: debug.nmxaccel_direct_rearm=1, done at the next companion flip''')
sub('''    if (!a || head != 0 || !gNmxRotLock || !fb->getProperty("NMXDirectScanout") || !fb->metaCast("NMXIntelGPUFB")) return false;
''','''    if (!a || head != 0 || !gNmxRotLock || !fb->getProperty("NMXDirectScanout") || !fb->metaCast("NMXIntelGPUFB")) return false;
    if (OSCompareAndSwap(1, 0, &gNmxDirectRearmReq)) {   // gfx-gpurot 2: NMXGPU 1.0.24 clears its latch (older ones refuse: harmless)
        struct NMXScanoutSurface rq;
        for (unsigned i = 0; i < sizeof rq; i++) ((volatile unsigned char *)&rq)[i] = 0;
        rq.version = NMX_SCANOUT_ABI_VERSION; rq.flags = NMX_SCANOUT_REARM;
        if (!gSymDirect) gSymDirect = OSSymbol::withCStringNoCopy(NMX_SCANOUT_FN_SURFACE);
        const IOReturn r0 = gSymDirect ? fb->callPlatformFunction(gSymDirect, false, &rq, nullptr, nullptr, nullptr) : kIOReturnNoMemory;
        gGpuRotLogs = 0;
        ALOG("gpurot: direct scan-out re-arm -> 0x%x", (unsigned)r0);
    }
''')
sub('''static int nmxaccel_gpu_rotate_sysctl SYSCTL_HANDLER_ARGS''','''static int nmxaccel_direct_rearm_sysctl SYSCTL_HANDLER_ARGS
{
    int v = 0;
    int err = sysctl_handle_int(oidp, &v, 0, req);
    if (err || req->newptr == 0) return err;
    if (v != 1) return EINVAL;
    OSCompareAndSwap(0, 1, &gNmxDirectRearmReq);
    return 0;
}
SYSCTL_PROC(_debug, OID_AUTO, nmxaccel_direct_rearm, CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED, nullptr, 0, nmxaccel_direct_rearm_sysctl, "I",
            "gfx-gpurot 2: write 1 = NMXGPU (1.0.24+) turns direct scan-out back on after a failed/slow commit, at the next companion flip");
static int nmxaccel_gpu_rotate_sysctl SYSCTL_HANDLER_ARGS''')
sub('''sysctl_register_oid(&sysctl__debug_nmxaccel_gpu_rotate); sysctl_register_oid(&sysctl__debug_nmxaccel_gpu_rotate_info);''',
'''sysctl_register_oid(&sysctl__debug_nmxaccel_gpu_rotate); sysctl_register_oid(&sysctl__debug_nmxaccel_gpu_rotate_info);
        sysctl_register_oid(&sysctl__debug_nmxaccel_direct_rearm);''')
open(p,'w').write(s); print('accel patched')

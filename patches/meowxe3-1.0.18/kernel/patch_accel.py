
import sys
p='/tmp/meow-build-scanout/kernel-work/stage-unified/kexts/NVRM/accel/nvrm-accel.cpp'
s=open('/tmp/meow-build-scanout/orig/nvrm-accel.cpp').read()
def rep(old,new,cnt=1):
    global s
    n=s.count(old)
    if n!=cnt: sys.exit('anchor count %d != %d: %r'%(n,cnt,old[:90]))
    s=s.replace(old,new)
# globals
rep('''static int gIopFastCopy = 1;       // MeowXE3: 1 = memcpy rows (vectorised), 0 = the volatile word loop
''','''static int gIopFastCopy = 1;       // MeowXE3: 1 = memcpy rows (vectorised), 0 = the volatile word loop
static int gIopNtCopy = 1;         // MeowXE3 1.0.18: 1 = rotated/scaled frames with MOVNTI non-temporal stores (nmx_fastcopy.h)
#ifdef NMX_ACCEL
static int gNmxDirectScanout = 0;  // MeowXE3 1.0.18: 1 = scan unrotated, unscaled frames out of their IOSurface (GGTT)
static int gNmxDirectFlush = 1;    // MeowXE3 1.0.18: 1 = CLFLUSHOPT the surface before its direct flip (display reads uncached)
static SInt64 gCntNmxDirectFlips, gCntNmxDirectRefused, gCntNmxDirectUs, gCntNmxDirectFlushUs;
static void nmxScanInstallSysctls(void);
#endif
''')
# direct flip attempt in iopCopySurface
rep('''        w = (unsigned)W; h = (unsigned)H; pitch = (unsigned)P;
    return iopCopyTail(fb, head, src, w, h, pitch, false);
}''','''        w = (unsigned)W; h = (unsigned)H; pitch = (unsigned)P;
#ifdef NMX_ACCEL
    // MeowXE3 1.0.18: an upright frame of the output's size is scanned out of the surface itself (no copy); any
    // refusal falls through to the copy below
    if (gNmxDirectScanout && nmxIopDirectFlip(fb, head, s, md, src, w, h, pitch)) return kIOReturnSuccess;
#endif
    return iopCopyTail(fb, head, src, w, h, pitch, false);
}''')
rep('''// The frame in IOSurface s onto head's panel: s's pixels must be in its memory (checked here as before).
IOReturn NVDisplayPipe::iopCopySurface(''','''#ifdef NMX_ACCEL
static bool nmxIopDirectFlip(IOService *fb, unsigned head, IOSurface *s, IOMemoryDescriptor *md,
                             const volatile unsigned int *src, unsigned w, unsigned h, unsigned pitch);
#endif
// The frame in IOSurface s onto head's panel: s's pixels must be in its memory (checked here as before).
IOReturn NVDisplayPipe::iopCopySurface(''')
# direct flip implementation after nmxResolveRotation
rep('''    case kNmxScanoutRot180: return 180u;
    default:                return 0u;
    }
}
''','''    case kNmxScanoutRot180: return 180u;
    default:                return 0u;
    }
}

#ifdef NMX_ACCEL
/*
 * MeowXE3 1.0.18 (scan-out part 2): direct scan-out. NMXGPU's heads publish NMXDirectScanout when started with
 * meowxe3-direct-scanout=1; they then take nmxScanoutSurface (nmx_scanout_abi.h): the surface's pages become a
 * GGTT-mapped framebuffer that is flipped onto the output (NMXGPU nmx_fb_bridge.c nmx_fb_direct_flip). Only a frame
 * that needs nothing done to it qualifies: BGRA, the output's exact size, no rotation (the panel with
 * meowxe3-fb-transform=5, or the extended-desktop head), pitch a multiple of 64. The display engine reads the pages
 * through an uncached PAT, so their lines are flushed out of the CPU caches first (CLFLUSHOPT, 0.2-0.8 ms per 16 MiB
 * on the X2, bench/). false = not taken: the caller copies the frame exactly as before.
 */
static int gNmxHaveClflushopt = -1;
static void nmxFlushLines(const volatile void *p, unsigned long long n)
{
    if (gNmxHaveClflushopt < 0) {
        uint32_t a = 7, b = 0, c = 0, d = 0;
        __asm__ volatile("cpuid" : "+a"(a), "=b"(b), "+c"(c), "=d"(d));
        gNmxHaveClflushopt = (b >> 23) & 1u;
    }
    const char *c0 = (const char *)((uintptr_t)p & ~(uintptr_t)63), *e = (const char *)p + n;
    __asm__ volatile("mfence" ::: "memory");
    if (gNmxHaveClflushopt)
        for (; c0 < e; c0 += 64) __asm__ volatile("clflushopt %0" :: "m"(*(const volatile char *)c0) : "memory");
    else
        for (; c0 < e; c0 += 64) __asm__ volatile("clflush %0" :: "m"(*(const volatile char *)c0) : "memory");
    __asm__ volatile("mfence" ::: "memory");
}
static const OSSymbol *gSymDirect;
static SInt32 gNmxDirectLogs;
static bool nmxIopDirectFlip(IOService *fb, unsigned head, IOSurface *s, IOMemoryDescriptor *md,
                             const volatile unsigned int *src, unsigned w, unsigned h, unsigned pitch)
{
    NVAccel *a = NVAccel::gAccel;
    if (!a || !fb || !s || !md || !src || (pitch & 63u) || !fb->getProperty("NMXDirectScanout")) return false;
    const bool ext = fb->metaCast("NMXIntelExtGPUFB") != nullptr;
    if (!ext && !fb->metaCast("NMXIntelGPUFB")) return false;
    // what the output scans out now: its size (the frame must be exactly that) and, for the panel, its rotation
    struct NVRMVramRequest vq;
    for (unsigned i = 0; i < sizeof vq; i++) ((volatile unsigned char *)&vq)[i] = 0;
    vq.version = NVRM_VRAM_ABI_VERSION;
    if (a->askFramebufferForScanout(&vq, fb) != kIOReturnSuccess || vq.width != w || vq.height != h) return false;
    if (!ext && nmxResolveRotation(vq.flags) != 0u) return false;
    const uint64_t t0 = mach_absolute_time();
    if (gNmxDirectFlush) nmxFlushLines(src, (unsigned long long)h * pitch);
    const uint64_t t1 = mach_absolute_time();
    struct NMXScanoutSurface q;
    for (unsigned i = 0; i < sizeof q; i++) ((volatile unsigned char *)&q)[i] = 0;
    q.version = NMX_SCANOUT_ABI_VERSION; q.surfaceId = s->getSurfaceID(); q.md = md;
    q.width = w; q.height = h; q.pitch = pitch; q.format = s->getPixelFormat(); q.flags = NMX_SCANOUT_FINAL;
    if (!gSymDirect) gSymDirect = OSSymbol::withCStringNoCopy(NMX_SCANOUT_FN_SURFACE);
    const IOReturn rr = gSymDirect ? fb->callPlatformFunction(gSymDirect, false, &q, nullptr, nullptr, nullptr) : kIOReturnNoMemory;
    const uint64_t t2 = mach_absolute_time();
    OSAddAtomic64((SInt64)((t1 - t0) / 1000), &gCntNmxDirectFlushUs);
    if (rr != kIOReturnSuccess) {
        const SInt64 nr = OSAddAtomic64(1, &gCntNmxDirectRefused);
        if (nr < 4 && gNmxDirectLogs < 12) {
            OSIncrementAtomic(&gNmxDirectLogs);
            ALOG("iop: direct scan-out of surface 0x%x %ux%u pitch %u on head %u refused (0x%x): copied", q.surfaceId, w, h,
                 pitch, head, (unsigned)rr);
        }
        return false;
    }
    gNmxFront.src = nullptr;                // nothing to re-copy: the output reads the surface
    const SInt64 n = OSAddAtomic64(1, &gCntNmxDirectFlips);
    OSAddAtomic64((SInt64)((t2 - t0) / 1000), &gCntNmxDirectUs);
    OSAddAtomic64(1, &gCntIopSrcSurf); OSAddAtomic64(1, &gCntIopOk); OSAddAtomic64(1, &gCntIopOkHead[head < kNvMaxFB ? head : 0]);
    if ((n < 3 || n == 600) && gNmxDirectLogs < 12) {
        OSIncrementAtomic(&gNmxDirectLogs);
        ALOG("iop: direct scan-out #%lld: surface 0x%x %ux%u pitch %u on %s (flush %llu us, flip %llu us)", (long long)n + 1,
             q.surfaceId, w, h, pitch, ext ? "the extended-desktop head" : "the panel",
             (unsigned long long)((t1 - t0) / 1000), (unsigned long long)((t2 - t1) / 1000));
    }
    return true;
}
#endif
''')
# fast copy header after nmxCopyScaled
rep('''        if (filter) nmxCopyScaledT<false, true>(dst, dpr, DW, DH, src, spr, SW, SH, rot);
        else        nmxCopyScaledT<false, false>(dst, dpr, DW, DH, src, spr, SW, SH, rot);
    }
}
''','''        if (filter) nmxCopyScaledT<false, true>(dst, dpr, DW, DH, src, spr, SW, SH, rot);
        else        nmxCopyScaledT<false, false>(dst, dpr, DW, DH, src, spr, SW, SH, rot);
    }
}
// MeowXE3 1.0.18 (scan-out part 1): MOVNTI copies (no SSE/AVX state), bit-identical to the ones above, 2.6-6.6x faster
// for the X2's 270 deg frame (bench/); debug.nmxaccel_fast_copy=0 / boot-arg meowxe3-fast-copy=0 = the copies above
#define NMX_FASTCOPY_SCALED 1
#include "nmx_fastcopy.h"
''')
rep('nmxCopyScaled(d + (size_t)ry * dpr + rx, dpr, rw, rh, src, pitch / 4u, w, h, 0u, gIopScaleFilter);',
    '(gIopNtCopy ? nmxCopyScaledNT : nmxCopyScaled)(d + (size_t)ry * dpr + rx, dpr, rw, rh, src, pitch / 4u, w, h, 0u, gIopScaleFilter);')
rep('nmxCopyScaled(d + (size_t)ry * dpr + rx, dpr, rw, rh, (const uint32_t *)src, spr, w, h, 0u, gIopScaleFilter);',
    '(gIopNtCopy ? nmxCopyScaledNT : nmxCopyScaled)(d + (size_t)ry * dpr + rx, dpr, rw, rh, (const uint32_t *)src, spr, w, h, 0u, gIopScaleFilter);')
rep('        nmxCopyScaled((uint32_t *)d, dpr, q.width, q.height, (const uint32_t *)src, spr, w, h, rot, gIopScaleFilter);',
    '        (gIopNtCopy ? nmxCopyScaledNT : nmxCopyScaled)((uint32_t *)d, dpr, q.width, q.height, (const uint32_t *)src, spr, w, h, rot, gIopScaleFilter);')
rep('''        nmxCopyRotated90((uint32_t *)d, dpr, (const uint32_t *)src, spr, w, h);''',
    '''        if (gIopNtCopy) nmxCopyRotated90NT((uint32_t *)d, dpr, (const uint32_t *)src, spr, w, h);
        else            nmxCopyRotated90((uint32_t *)d, dpr, (const uint32_t *)src, spr, w, h);''')
rep('''        nmxCopyRotated270((uint32_t *)d, dpr, (const uint32_t *)src, spr, w, h);''',
    '''        if (gIopNtCopy) nmxCopyRotated270NT((uint32_t *)d, dpr, (const uint32_t *)src, spr, w, h);
        else            nmxCopyRotated270((uint32_t *)d, dpr, (const uint32_t *)src, spr, w, h);''')
rep('''        nmxCopyRotated180((uint32_t *)d, dpr, (const uint32_t *)src, spr, w, h);''',
    '''        if (gIopNtCopy) nmxCopyRotated180NT((uint32_t *)d, dpr, (const uint32_t *)src, spr, w, h);
        else            nmxCopyRotated180((uint32_t *)d, dpr, (const uint32_t *)src, spr, w, h);''')
# sysctl install
rep('''    sysctl_register_oid(&sysctl__debug_nmxaccel_headless);
    nmxWdInstallSysctls();   // MeowXE3 logout watchdog (debug.nmxaccel_logout_watchdog*)
''','''    sysctl_register_oid(&sysctl__debug_nmxaccel_headless);
    nmxWdInstallSysctls();   // MeowXE3 logout watchdog (debug.nmxaccel_logout_watchdog*)
    nmxScanInstallSysctls(); // MeowXE3 1.0.18 scan-out fast copy / direct scan-out (debug.nmxaccel_fast_copy, _direct_*)
''')
s += '''
#ifdef NMX_ACCEL
// MeowXE3 1.0.18 scan-out switches and counters
SYSCTL_INT(_debug, OID_AUTO, nmxaccel_fast_copy, CTLFLAG_RW | CTLFLAG_LOCKED, &gIopNtCopy, 0,
           "1.0.18: 1 = rotated/scaled frames copied with MOVNTI non-temporal stores (default), 0 = the 1.0.17 copies");
SYSCTL_INT(_debug, OID_AUTO, nmxaccel_direct_scanout, CTLFLAG_RW | CTLFLAG_LOCKED, &gNmxDirectScanout, 0,
           "1.0.18: 1 = scan unrotated output-sized frames out of their IOSurface through the GGTT (needs NMXGPU with "
           "meowxe3-direct-scanout=1; any refusal is a copied frame), 0 = copy every frame (default)");
SYSCTL_INT(_debug, OID_AUTO, nmxaccel_direct_flush, CTLFLAG_RW | CTLFLAG_LOCKED, &gNmxDirectFlush, 0,
           "1.0.18: 1 = flush a surface's cache lines (CLFLUSHOPT) before its direct flip (default), 0 = do not");
NVACCEL_CNT(nmxaccel_direct_flips,    gCntNmxDirectFlips,   "1.0.18: frames scanned out of their own surface (no copy)");
NVACCEL_CNT(nmxaccel_direct_refused,  gCntNmxDirectRefused, "1.0.18: frames NMXGPU would not scan out directly (copied)");
NVACCEL_CNT(nmxaccel_direct_us,       gCntNmxDirectUs,      "1.0.18: total microseconds in direct flips (flush + flip)");
NVACCEL_CNT(nmxaccel_direct_flush_us, gCntNmxDirectFlushUs, "1.0.18: total microseconds flushing surfaces for direct flips");
static void nmxScanInstallSysctls(void)
{
    int v = 0;
    if (PE_parse_boot_argn("meowxe3-fast-copy", &v, sizeof v)) gIopNtCopy = v ? 1 : 0;
    v = 0;
    if (PE_parse_boot_argn("meowxe3-direct-scanout", &v, sizeof v)) gNmxDirectScanout = (v == 1) ? 1 : 0;
    sysctl_register_oid(&sysctl__debug_nmxaccel_fast_copy);
    sysctl_register_oid(&sysctl__debug_nmxaccel_direct_scanout); sysctl_register_oid(&sysctl__debug_nmxaccel_direct_flush);
    sysctl_register_oid(&sysctl__debug_nmxaccel_direct_flips);   sysctl_register_oid(&sysctl__debug_nmxaccel_direct_refused);
    sysctl_register_oid(&sysctl__debug_nmxaccel_direct_us);      sysctl_register_oid(&sysctl__debug_nmxaccel_direct_flush_us);
    ALOG("scan-out: fast copy %s (meowxe3-fast-copy / debug.nmxaccel_fast_copy), direct scan-out %s (meowxe3-direct-scanout / "
         "debug.nmxaccel_direct_scanout)", gIopNtCopy ? "on" : "off", gNmxDirectScanout ? "on" : "off");
}
#endif
'''
open(p,'w').write(s)
print('accel patched')


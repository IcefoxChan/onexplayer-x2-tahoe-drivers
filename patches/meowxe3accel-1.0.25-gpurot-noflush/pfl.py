
p='/private/tmp/meow-build-gpurot/src-fl/kexts/NVRM/accel/nvrm-accel.cpp'
s=open(p).read()
def rep(a,b):
    global s
    assert s.count(a)==1, a[:60]
    s=s.replace(a,b)
rep('struct NmxRotComp { unsigned id; IOSurface *s; IOMemoryDescriptor *md; IOMemoryMap *map; uint64_t used; };',
    'struct NmxRotComp { unsigned id; IOSurface *s; IOMemoryDescriptor *md; IOMemoryMap *map; uint64_t used; unsigned flushed; };')
rep('    c->id = 0; c->s = nullptr; c->md = nullptr; c->map = nullptr; c->used = 0;\n}',
    '    c->id = 0; c->s = nullptr; c->md = nullptr; c->map = nullptr; c->used = 0; c->flushed = 0;\n}')
rep('''    if (gNmxDirectFlush) nmxFlushLines((const volatile void *)c->map->getVirtualAddress(), (unsigned long long)h * pitch);
    const uint64_t t1 = mach_absolute_time();''',
'''    /* 1.0.25 gpurot-noflush: on this part the GPU's writes reach memory at the end of the batch (its L3 is flushed; the
       CPU caches are not in the GPU's write path), so a full CLFLUSHOPT of the 16 MB companion (~1.2 ms CPU a frame) only
       matters for lines the CPU itself dirtied (the zero-fill when the surface was made). Each companion is flushed on its
       first 2 flips, then not. debug.nmxaccel_gpurot_flush_always=1 (or boot-arg meowxe3-gpurot-flush=1) flushes every
       frame as before. debug.nmxaccel_gpurot_verify=N compares the next N unflushed frames read through an uncached
       mapping (what the display reads) with the cached view, every 8th row; mismatching rows count in gpurot_verify_bad. */
    const bool doFlush = gNmxDirectFlush && (gNmxGpuRotFlushAlways || c->flushed < 2);
    if (doFlush) { nmxFlushLines((const volatile void *)c->map->getVirtualAddress(), (unsigned long long)h * pitch); c->flushed++; }
    else if (gNmxGpuRotVerify > 0) nmxGpuRotVerifyComp(c, h, pitch);
    const uint64_t t1 = mach_absolute_time();''')
rep('static void nmxGpuRotDropComp(NmxRotComp *c)\n{',
'''static int gNmxGpuRotFlushAlways = 0;   // 1.0.25
static int gNmxGpuRotVerify = 0;        // 1.0.25: frames left to verify
static SInt64 gCntGpuRotVerified, gCntGpuRotVerifyBad, gCntGpuRotVerifyRows;
static void nmxGpuRotVerifyComp(NmxRotComp *c, unsigned h, unsigned pitch)
{
    gNmxGpuRotVerify--;
    IOMemoryMap *uc = c->md->map(kIOMapReadOnly | kIOMapInhibitCache);
    if (!uc) { OSAddAtomic64(1000000, &gCntGpuRotVerifyBad); return; }
    const volatile uint64_t *u = (const volatile uint64_t *)uc->getVirtualAddress();
    const volatile uint64_t *w = (const volatile uint64_t *)c->map->getVirtualAddress();
    SInt64 bad = 0, rows = 0;
    for (unsigned y = 0; y < h; y += 8) {
        const unsigned off = (y * pitch) / 8, n = pitch / 8;
        bool rowbad = false;
        for (unsigned i = 0; i < n; i++) if (u[off + i] != w[off + i]) { rowbad = true; break; }
        rows++; if (rowbad) bad++;
    }
    uc->release();
    OSAddAtomic64(1, &gCntGpuRotVerified); OSAddAtomic64(rows, &gCntGpuRotVerifyRows); OSAddAtomic64(bad, &gCntGpuRotVerifyBad);
    if (bad && gGpuRotLogs++ < 8) ALOG("gpurot: verify companion 0x%x: %lld of %lld rows differ uncached vs cached", c->id, (long long)bad, (long long)rows);
}
static void nmxGpuRotDropComp(NmxRotComp *c)
{''')
rep('NVACCEL_CNT(nmxaccel_gpu_rotate_flush_us, gCntGpuRotFlushUs,   "gfx-gpurot: total microseconds flushing companions");',
'''NVACCEL_CNT(nmxaccel_gpu_rotate_flush_us, gCntGpuRotFlushUs,   "gfx-gpurot: total microseconds flushing companions");
SYSCTL_INT(_debug, OID_AUTO, nmxaccel_gpurot_flush_always, CTLFLAG_RW | CTLFLAG_LOCKED, &gNmxGpuRotFlushAlways, 0, "1.0.25: 1 = flush every companion flip (old), 0 = first 2 per companion");
SYSCTL_INT(_debug, OID_AUTO, nmxaccel_gpurot_verify, CTLFLAG_RW | CTLFLAG_LOCKED, &gNmxGpuRotVerify, 0, "1.0.25: verify the next N unflushed companion flips (uncached vs cached)");
NVACCEL_CNT(nmxaccel_gpurot_verified,    gCntGpuRotVerified,   "1.0.25: companion frames verified");
NVACCEL_CNT(nmxaccel_gpurot_verify_rows, gCntGpuRotVerifyRows, "1.0.25: rows compared");
NVACCEL_CNT(nmxaccel_gpurot_verify_bad,  gCntGpuRotVerifyBad,  "1.0.25: rows that differed (display would show stale pixels)");''')
rep('''        sysctl_register_oid(&sysctl__debug_nmxaccel_gpu_rotate_flush_us); sysctl_register_oid(&sysctl__debug_nmxaccel_gpu_rotate_flip_us);
        nmxGfxRegister();''',
'''        sysctl_register_oid(&sysctl__debug_nmxaccel_gpu_rotate_flush_us); sysctl_register_oid(&sysctl__debug_nmxaccel_gpu_rotate_flip_us);
        { int fa = 0; if (PE_parse_boot_argn("meowxe3-gpurot-flush", &fa, sizeof fa)) gNmxGpuRotFlushAlways = fa == 1; }
        sysctl_register_oid(&sysctl__debug_nmxaccel_gpurot_flush_always); sysctl_register_oid(&sysctl__debug_nmxaccel_gpurot_verify);
        sysctl_register_oid(&sysctl__debug_nmxaccel_gpurot_verified); sysctl_register_oid(&sysctl__debug_nmxaccel_gpurot_verify_rows);
        sysctl_register_oid(&sysctl__debug_nmxaccel_gpurot_verify_bad);
        nmxGfxRegister();''')
open(p,'w').write(s); print('patched')


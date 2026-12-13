
/*
 * MeowXE3 1.0.18 (scan-out part 2): direct scan-out. NMXAccel asks a head to scan a presented IOSurface out of its own
 * pages (NMXVGAFB's nmxScanoutSurface contract, nmx_scanout_abi.h, same layout below) instead of copying it; the DRM
 * side makes the pages a GGTT-mapped framebuffer and flips it on (nmx_fb_bridge.c, nmx_fb_direct_flip). Off unless
 * boot-arg (or NVRAM) meowxe3-direct-scanout=1; heads then publish NMXDirectScanout, which NMXAccel looks for. The
 * panel takes it only unrotated (meowxe3-fb-transform=5 or no meowxe3-rotate), so the surface is its mode's size.
 * Any refusal here is a copied frame, as before.
 */
#define NMX_SCANOUT_ABI_VERSION 2u
struct NMXScanoutSurface {
    unsigned int version;
    unsigned int surfaceId;
    void        *md;
    unsigned int width, height, pitch;
    unsigned int format;
    unsigned long long ns;
    unsigned int flags;
};
static int gNmxDirectCap = -1;
static bool nmxDirectEnabled()
{
    if (gNmxDirectCap < 0) {
        int v = 0;
        if (!PE_parse_boot_argn("meowxe3-direct-scanout", &v, sizeof(v)))
            v = nmx_xnu_nvram_int("meowxe3-direct-scanout");
        gNmxDirectCap = v == 1 ? 1 : 0;
    }
    return gNmxDirectCap == 1;
}
/* the bridge is done with a surface's pages (its framebuffer died, or it refused them) */
extern "C" void nmx_fb_direct_md_release(void *ctx)
{
    IOMemoryDescriptor *md = (IOMemoryDescriptor *)ctx;
    if (md) { md->complete(); md->release(); }
}
static SInt32 gNmxDirectLogs;
static IOReturn nmxDirectScanout(void *dev, int head, NMXScanoutSurface *q, uint32_t rotFlags)
{
    if (!dev || !q || q->version < NMX_SCANOUT_ABI_VERSION || !q->md) return kIOReturnBadArgument;
    if (!nmxDirectEnabled()) return kIOReturnUnsupported;
    if (head == 0 && (rotFlags & NMX_SCANOUT_ROT_MASK)) return kIOReturnUnsupported;    /* the CPU rotates those */
    if (q->format != 0x42475241u || !q->width || !q->height || q->width > 8192 || q->height > 8192 ||
        q->pitch < q->width * 4u || (q->pitch & 63u))
        return kIOReturnUnsupported;
    const uint64_t t0 = mach_absolute_time();
    IOMemoryDescriptor *md = (IOMemoryDescriptor *)q->md;
    struct nmx_direct_req r;
    bzero(&r, sizeof(r));
    r.cookie = (uint64_t)(uintptr_t)md;
    r.surface_id = q->surfaceId; r.width = q->width; r.height = q->height; r.pitch = q->pitch;
    r.size = ((uint64_t)q->pitch * q->height + PAGE_MASK) & ~(uint64_t)PAGE_MASK;
    int err = nmx_fb_direct_flip(dev, head, &r);          /* a framebuffer made earlier for this surface */
    if (err == ENOENT) {
        if (md->getLength() < r.size) return kIOReturnUnsupported;
        const uint32_t maxRuns = (uint32_t)(r.size / PAGE_SIZE);
        const vm_size_t bytes = (vm_size_t)maxRuns * sizeof(struct nmx_direct_run);
        struct nmx_direct_run *runs = (struct nmx_direct_run *)IOMalloc(bytes);
        if (!runs) return kIOReturnNoMemory;
        if (md->prepare() != kIOReturnSuccess) { IOFree(runs, bytes); return kIOReturnVMError; }
        uint32_t n = 0;
        uint64_t off = 0;
        while (off < r.size) {
            IOByteCount len = 0;
            addr64_t pa = md->getPhysicalSegment(off, &len, kIOMemoryMapperNone);
            if (!pa || !len || (pa & PAGE_MASK)) { n = 0; break; }
            if (len > r.size - off) len = (IOByteCount)(r.size - off);
            if (n && runs[n - 1].phys + runs[n - 1].len == pa) runs[n - 1].len += len;
            else if (n < maxRuns) { runs[n].phys = pa; runs[n].len = len; n++; }
            else { n = 0; break; }
            off += len;
        }
        if (!n) {
            md->complete();
            IOFree(runs, bytes);
            return kIOReturnUnsupported;
        }
        md->retain();                                   /* given to the bridge with the runs (released by it) */
        r.runs = runs; r.nruns = n;
        r.release = nmx_fb_direct_md_release; r.release_ctx = md;
        err = nmx_fb_direct_flip(dev, head, &r);
        IOFree(runs, bytes);                            /* the bridge copied them */
    }
    q->ns = mach_absolute_time() - t0;                  /* x86: the timebase is ns */
    if (err && gNmxDirectLogs < 12 && err != ERANGE && err != EBUSY) {
        OSIncrementAtomic(&gNmxDirectLogs);
        FBLOG("direct scan-out: head %d surface 0x%x %ux%u pitch %u refused (%d): copied", head, q->surfaceId, q->width,
              q->height, q->pitch, err);
    }
    return err ? kIOReturnError : kIOReturnSuccess;
}


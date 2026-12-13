/*
 * MeowXE3 1.0.18: direct (zero-copy) scan-out of a presented IOSurface through the GGTT (override/src/nmx_fb_bridge.c).
 * head 0 = the panel (its mode's size, no rotation), 1 = the extended-desktop head. A request without runs only flips a
 * buffer made earlier for the same (cookie, surface_id, geometry) and answers ENOENT when there is none; with runs the
 * bridge takes the pages: release(release_ctx) is called exactly once, when it no longer needs them (at once on an
 * error). Returns 0 when the surface is on the output, else an errno and the caller copies the frame as before.
 */
struct nmx_direct_run { uint64_t phys, len; };
struct nmx_direct_req {
    uint64_t cookie;                    /* the surface's IOMemoryDescriptor */
    uint32_t surface_id, width, height, pitch;
    uint64_t size;                      /* height * pitch rounded up to a page */
    const struct nmx_direct_run *runs;
    uint32_t nruns;
    void (*release)(void *ctx);
    void *release_ctx;
};
int nmx_fb_direct_flip(void *dev, int head, const struct nmx_direct_req *r);
int nmx_fb_direct_home(void *dev, int head);


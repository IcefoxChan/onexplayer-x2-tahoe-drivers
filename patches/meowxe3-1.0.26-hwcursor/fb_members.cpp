
    /* MeowXE3 1.0.26: hardware cursor on the panel pipe's cursor plane (x2-ci/hwcursor-plan.md). Off unless NVRAM
       meowxe3-hwcursor=1. WindowServer's image is converted, premultiplied, scaled from the mode to the panel surface
       (2/3 at the 3840x2400 HiDPI mode), rotated to the panel and staged; a thread call hands it and every move to
       the bridge (nmx_fb_cursor_update), so setCursorState never waits on a commit. */
    static constexpr uint32_t kHcDim = 256;
    static constexpr uint32_t kHcBytes = kHcDim * kHcDim * 4;
    bool fHwCursor = false;
    thread_call_t fHcCall = nullptr;
    IOSimpleLock *fHcLock = nullptr;   /* held only for copies: setCursorState may run with preemption off */
    uint32_t *fHcConv = nullptr;          /* convertCursorImage's output, kHcConvMax^2 */
    static constexpr uint32_t kHcConvMax = 512;
    uint32_t *fHcPend = nullptr, *fHcWork = nullptr, *fHcTmp = nullptr;
    volatile SInt32 fHcSeq = 0;
    bool fHcDirty = false, fHcHave = false, fHcVis = false;
    SInt32 fHcX = 0, fHcY = 0;
    uint32_t fHcHotX = 0, fHcHotY = 0, fHcSW = 0, fHcSH = 0, fHcSHotX = 0, fHcSHotY = 0, fHcNum = 1, fHcDen = 1;
    uint64_t fHcImages = 0, fHcStates = 0, fHcDeclined = 0, fHcRuns = 0, fHcErrs = 0;
    uint32_t fHcMaxW = 0, fHcMaxH = 0, fHcLastW = 0, fHcLastH = 0;
    int fHcLastErr = 0;
    unsigned fHcLogs = 0, fHcDeclLogs = 0;

    void hcKick() {
        OSIncrementAtomic(&fHcSeq);
        if (fHcCall && !fStopping) thread_call_enter(fHcCall);
    }
    static void hcFire(thread_call_param_t p0, thread_call_param_t) { ((NMXGPUFB *)p0)->hcWorkLoop(); }
    void hcPanelPos(SInt32 x, SInt32 y, uint32_t hx, uint32_t hy, uint32_t num, uint32_t den, uint32_t sw, uint32_t sh,
                    uint32_t shx, uint32_t shy, int *px, int *py) const {
        const int64_t sx0 = ((int64_t)(x + (SInt32)hx) * num) / den - shx;
        const int64_t sy0 = ((int64_t)(y + (SInt32)hy) * num) / den - shy;
        const int64_t W = fLogWidth, H = fLogHeight;
        switch (fRotateDeg) {
        case 270: *px = (int)sy0;           *py = (int)(W - sx0 - sw); break;   /* S(x,y) = panel(col y, row W-1-x) */
        case 90:  *px = (int)(H - sy0 - sh); *py = (int)sx0;           break;
        case 180: *px = (int)(W - sx0 - sw); *py = (int)(H - sy0 - sh); break;
        default:  *px = (int)sx0;           *py = (int)sy0;           break;
        }
    }
    void hcPublish() {
        uint64_t b[8] = {};
        if (fDev) nmx_fb_cursor_stats(fDev, b);
        OSDictionary *d = OSDictionary::withCapacity(20);
        if (!d) return;
        struct { const char *k; uint64_t v; } kv[] = {
            {"enabled", fHwCursor}, {"images", fHcImages}, {"states", fHcStates}, {"declined", fHcDeclined},
            {"worker-runs", fHcRuns}, {"errors", fHcErrs}, {"last-error", (uint64_t)fHcLastErr},
            {"max-w", fHcMaxW}, {"max-h", fHcMaxH}, {"last-w", fHcLastW}, {"last-h", fHcLastH},
            {"scale-num", fHcNum}, {"scale-den", fHcDen},
            {"plane-calls", b[0]}, {"plane-images", b[1]}, {"plane-moves", b[2]}, {"plane-applied", b[3]},
            {"plane-hides", b[4]}, {"plane-fails", b[5]}, {"plane-last-err", b[6]}, {"plane-skipped", b[7]},
        };
        for (auto &e : kv) {
            OSNumber *n = OSNumber::withNumber((unsigned long long)e.v, 64);
            if (n) { d->setObject(e.k, n); n->release(); }
        }
        setProperty("MeowXE3HWCursor", d);
        d->release();
    }
    void hcWorkLoop() {
        if (!fHwCursor || !fHcLock || fStopping) return;
        bool img = false;
        for (int loop = 0; loop < 8 && !fStopping; loop++) {
            IOSimpleLockLock(fHcLock);
            const SInt32 seq = fHcSeq;
            const bool newImg = fHcDirty;
            if (newImg) { memcpy(fHcWork, fHcPend, kHcBytes); fHcDirty = false; img = true; }
            const bool vis = fHcVis && fHcHave;
            const SInt32 x = fHcX, y = fHcY;
            const uint32_t hx = fHcHotX, hy = fHcHotY, num = fHcNum, den = fHcDen, sw = fHcSW, sh = fHcSH;
            const uint32_t shx = fHcSHotX, shy = fHcSHotY;
            IOSimpleLockUnlock(fHcLock);
            int px = 0, py = 0;
            if (vis) hcPanelPos(x, y, hx, hy, num, den, sw, sh, shx, shy, &px, &py);
            const int err = fDev ? nmx_fb_cursor_update(fDev, newImg ? fHcWork : nullptr, px, py, vis) : ENODEV;
            fHcRuns++;
            if (err && err != EAGAIN) {
                fHcErrs++;
                fHcLastErr = err;
                if (fHcErrs <= 8) FBLOG("hwcursor: plane update failed (%d) at %d,%d vis %d", err, px, py, vis);
            }
            if (fHcSeq == seq) break;
        }
        if (img || fHcRuns <= 4 || (fHcRuns & 511) == 0) hcPublish();
    }

    /* the image as the plane takes it: straight ARGB w x h (rows of w) -> premultiplied, scaled num/den, rotated, 256x256 */
    bool hcStage(const uint32_t *src, uint32_t w, uint32_t h, uint32_t num, uint32_t den, uint32_t *out,
                 uint32_t *sw_out, uint32_t *sh_out) const {
        const uint32_t sw = (uint32_t)(((uint64_t)w * num + den - 1) / den), sh = (uint32_t)(((uint64_t)h * num + den - 1) / den);
        if (!sw || !sh || sw > kHcDim || sh > kHcDim) return false;
        bzero(out, kHcBytes);
        for (uint32_t dy = 0; dy < sh; dy++) {
            uint32_t y0 = (uint32_t)(((uint64_t)dy * den) / num), y1 = (uint32_t)(((uint64_t)(dy + 1) * den) / num);
            if (y0 >= h) y0 = h - 1;
            if (y1 <= y0) y1 = y0 + 1;
            if (y1 > h) y1 = h;
            for (uint32_t dx = 0; dx < sw; dx++) {
                uint32_t x0 = (uint32_t)(((uint64_t)dx * den) / num), x1 = (uint32_t)(((uint64_t)(dx + 1) * den) / num);
                if (x0 >= w) x0 = w - 1;
                if (x1 <= x0) x1 = x0 + 1;
                if (x1 > w) x1 = w;
                uint32_t sa = 0, sr = 0, sg = 0, sb = 0, n = 0;
                for (uint32_t yy = y0; yy < y1; yy++)
                    for (uint32_t xx = x0; xx < x1; xx++) {
                        const uint32_t p = src[yy * w + xx];
                        const uint32_t a = p >> 24;
                        sa += a;
                        sr += (((p >> 16) & 0xFF) * a + 127) / 255;
                        sg += (((p >> 8) & 0xFF) * a + 127) / 255;
                        sb += ((p & 0xFF) * a + 127) / 255;
                        n++;
                    }
                if (!n || !sa) continue;
                const uint32_t q = ((sa / n) << 24) | ((sr / n) << 16) | ((sg / n) << 8) | (sb / n);
                uint32_t u, v;
                switch (fRotateDeg) {
                case 270: u = dy;          v = sw - 1 - dx; break;
                case 90:  u = sh - 1 - dy; v = dx;          break;
                case 180: u = sw - 1 - dx; v = sh - 1 - dy; break;
                default:  u = dx;          v = dy;          break;
                }
                out[v * kHcDim + u] = q;
            }
        }
        *sw_out = sw;
        *sh_out = sh;
        return true;
    }
    void hcHide() {
        if (!fHcLock) return;
        IOSimpleLockLock(fHcLock);
        const bool was = fHcHave;
        fHcHave = false;
        IOSimpleLockUnlock(fHcLock);
        if (was) hcKick();
    }

public:
    bool hcInit() {
        fHwCursor = nmx_xnu_nvram_int("meowxe3-hwcursor") == 1;
        if (!fHwCursor) {
            FBLOG("hwcursor: off (software cursor; NVRAM meowxe3-hwcursor=1 turns the cursor plane on)");
            return true;
        }
        fHcLock = IOSimpleLockAlloc();
        fHcConv = (uint32_t *)IOMalloc(kHcConvMax * kHcConvMax * 4);
        fHcPend = (uint32_t *)IOMalloc(kHcBytes);
        fHcWork = (uint32_t *)IOMalloc(kHcBytes);
        fHcTmp = (uint32_t *)IOMalloc(kHcBytes);
        fHcCall = thread_call_allocate(hcFire, this);
        if (!fHcLock || !fHcPend || !fHcWork || !fHcTmp || !fHcConv || !fHcCall) {
            FBLOG("hwcursor: no memory - staying with the software cursor");
            fHwCursor = false;
            return true;
        }
        bzero(fHcPend, kHcBytes);
        bzero(fHcWork, kHcBytes);
        FBLOG("hwcursor: ON (NVRAM meowxe3-hwcursor=1): cursor plane %ux%u ARGB, rot %u deg", kHcDim, kHcDim, fRotateDeg);
        return true;
    }
    void hcFini() {
        fHwCursor = false;
        if (fHcCall) {
            thread_call_cancel(fHcCall);
            while (!thread_call_free(fHcCall)) { thread_call_cancel(fHcCall); IOSleep(5); }
            fHcCall = nullptr;
        }
    }
    void free() override {
        hcFini();
        if (fHcPend) { IOFree(fHcPend, kHcBytes); fHcPend = nullptr; }
        if (fHcWork) { IOFree(fHcWork, kHcBytes); fHcWork = nullptr; }
        if (fHcTmp) { IOFree(fHcTmp, kHcBytes); fHcTmp = nullptr; }
        if (fHcConv) { IOFree(fHcConv, kHcConvMax * kHcConvMax * 4); fHcConv = nullptr; }
        if (fHcLock) { IOSimpleLockFree(fHcLock); fHcLock = nullptr; }
        IOFramebuffer::free();
    }

    IOReturn setCursorImage(void *cursorImage) override {
        if (!fHwCursor || !fHcLock) return kIOReturnUnsupported;
        uint32_t mw = 0, mh = 0;
        uint32_t num = 1, den = 1;
        if (modeGeometry(fCurMode, &mw, &mh, nullptr, nullptr) && mw && mw != fLogWidth) { num = fLogWidth; den = mw; }
        uint32_t D = (uint32_t)(((uint64_t)kHcDim * den) / num);   /* the largest image that still fits the plane */
        if (D > kHcConvMax) D = kHcConvMax;
        if (D < 32) D = 32;
        const uint32_t bytes = D * D * 4;
        uint32_t *staging = fHcConv;
        bzero(staging, bytes);
        IOHardwareCursorDescriptor d; bzero(&d, sizeof d);
        d.majorVersion = kHardwareCursorDescriptorMajorVersion;
        d.minorVersion = kHardwareCursorDescriptorMinorVersion;
        d.width = D; d.height = D;
        d.bitDepth = 32;
        d.supportedSpecialEncodings = kTransparentEncodedPixel;
        IOHardwareCursorInfo ci; bzero(&ci, sizeof ci);
        ci.majorVersion = kHardwareCursorInfoMajorVersion;
        ci.minorVersion = kHardwareCursorInfoMinorVersion;
        ci.hardwareCursorData = (UInt8 *)staging;
        const bool conv = convertCursorImage(cursorImage, &d, &ci);
        uint32_t sw = 0, sh = 0;
        const bool ok = conv && ci.cursorWidth && ci.cursorHeight && ci.cursorWidth <= D && ci.cursorHeight <= D &&
                        hcStage(staging, ci.cursorWidth, ci.cursorHeight, num, den, fHcTmp, &sw, &sh);
        if (!ok) {
            /* the discovery call (nothing converted), or larger than the plane (an enlarged cursor): software */
            if (conv) {
                fHcDeclined++;
                if (fHcDeclLogs++ < 16)
                    FBLOG("hwcursor: image %ux%u (mode %ux%u, scale %u/%u, limit %u) too large: software cursor",
                          (unsigned)ci.cursorWidth, (unsigned)ci.cursorHeight, mw, mh, num, den, D);
            }
            hcHide();
            return kIOReturnUnsupported;
        }
        const bool newMax = ci.cursorWidth > fHcMaxW || ci.cursorHeight > fHcMaxH;
        if (ci.cursorWidth > fHcMaxW) fHcMaxW = ci.cursorWidth;
        if (ci.cursorHeight > fHcMaxH) fHcMaxH = ci.cursorHeight;
        fHcLastW = ci.cursorWidth; fHcLastH = ci.cursorHeight;
        fHcImages++;
        if (fHcLogs < 16 || newMax) {
            fHcLogs++;
            FBLOG("hwcursor: image %llu: %ux%u hot %u,%u (mode %ux%u, scale %u/%u) -> %ux%u on the plane", fHcImages,
                  (unsigned)ci.cursorWidth, (unsigned)ci.cursorHeight, (unsigned)ci.cursorHotSpotX,
                  (unsigned)ci.cursorHotSpotY, mw, mh, num, den, sw, sh);
        }
        IOSimpleLockLock(fHcLock);
        memcpy(fHcPend, fHcTmp, kHcBytes);
        fHcDirty = true;
        fHcHave = true;
        fHcHotX = ci.cursorHotSpotX; fHcHotY = ci.cursorHotSpotY;
        fHcNum = num; fHcDen = den; fHcSW = sw; fHcSH = sh;
        fHcSHotX = (uint32_t)(((uint64_t)ci.cursorHotSpotX * num) / den);
        fHcSHotY = (uint32_t)(((uint64_t)ci.cursorHotSpotY * num) / den);
        IOSimpleLockUnlock(fHcLock);
        hcKick();
        return kIOReturnSuccess;
    }

    IOReturn setCursorState(SInt32 x, SInt32 y, bool visible) override {
        if (!fHwCursor || !fHcLock) return kIOReturnUnsupported;
        IOSimpleLockLock(fHcLock);
        fHcX = x; fHcY = y; fHcVis = visible;
        IOSimpleLockUnlock(fHcLock);
        fHcStates++;
        hcKick();
        return kIOReturnSuccess;
    }
private:


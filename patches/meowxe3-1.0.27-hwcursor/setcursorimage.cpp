    IOReturn setCursorImage(void *cursorImage) override {
        if (!fHwCursor || !fHcLock || !fHcConv) return kIOReturnUnsupported;   /* switched off (NVRAM) or no memory */
        uint32_t mw = 0, mh = 0;
        uint32_t num = 1, den = 1;
        if (modeGeometry(fCurMode, &mw, &mh, nullptr, nullptr) && mw && mw != fLogWidth) { num = fLogWidth; den = mw; }
        /* 1.0.27: one constant descriptor for every mode. IOGraphics records it once (IOFBCursorInfo, at the discovery
           call) and checks every later image against it; 1.0.26's mode-dependent limit (256 at the login mode, 384 at
           HiDPI) sent the enlarged (shake) pointer back to the software cursor. Anything bigger than the plane is
           scaled down to fit 256x256 below. */
        const uint32_t D = kHcConvMax;
        bzero(fHcConv, (size_t)D * D * 4);
        IOHardwareCursorDescriptor d; bzero(&d, sizeof d);
        d.majorVersion = kHardwareCursorDescriptorMajorVersion;
        d.minorVersion = kHardwareCursorDescriptorMinorVersion;
        d.width = D; d.height = D;
        d.bitDepth = 32;
        d.supportedSpecialEncodings = kTransparentEncodedPixel;
        IOHardwareCursorInfo ci; bzero(&ci, sizeof ci);
        ci.majorVersion = kHardwareCursorInfoMajorVersion;
        ci.minorVersion = kHardwareCursorInfoMinorVersion;
        ci.hardwareCursorData = (UInt8 *)fHcConv;
        const bool conv = convertCursorImage(cursorImage, &d, &ci);
        if (!conv && cursorImage == nullptr) {      /* IOGraphics' discovery call: records the descriptor, no image */
            fHcDiscovery++;
            return kIOReturnUnsupported;
        }
        int why = 0;
        uint32_t sw = 0, sh = 0, en = num, ed = den;
        if (!conv) why = kHcWhyConvert;                                   /* format, or larger than 1024x1024 */
        else if (!ci.cursorWidth || !ci.cursorHeight || ci.cursorWidth > D || ci.cursorHeight > D) why = kHcWhySize;
        else {
            const uint32_t m = ci.cursorWidth > ci.cursorHeight ? ci.cursorWidth : ci.cursorHeight;
            if ((uint64_t)m * num > (uint64_t)kHcDim * den) { en = kHcDim; ed = m; }   /* shrink to fit, aspect kept */
            if (!hcStage(fHcConv, ci.cursorWidth, ci.cursorHeight, en, ed, fHcTmp, &sw, &sh)) why = kHcWhyStage;
        }
        if (why) {
            fHcFallbacks++;
            fHcFailWhy = why;
            fHcFailW = ci.cursorWidth; fHcFailH = ci.cursorHeight;
            if (why == kHcWhyConvert) fHcConvFails++;
            if (fHcDeclLogs++ < 32)
                FBLOG("hwcursor: FALLBACK to software cursor (%s): image %ux%u (mode %ux%u, descriptor %u)",
                      why == kHcWhyConvert ? "convertCursorImage refused" : why == kHcWhySize ? "bad size" : "stage failed",
                      (unsigned)ci.cursorWidth, (unsigned)ci.cursorHeight, mw, mh, D);
            hcHide();
            hcPublish();
            return kIOReturnUnsupported;
        }
        const bool shrunk = en != num || ed != den;
        if (shrunk) fHcShrunk++;
        const bool newMax = ci.cursorWidth > fHcMaxW || ci.cursorHeight > fHcMaxH;
        if (ci.cursorWidth > fHcMaxW) fHcMaxW = ci.cursorWidth;
        if (ci.cursorHeight > fHcMaxH) fHcMaxH = ci.cursorHeight;
        fHcLastW = ci.cursorWidth; fHcLastH = ci.cursorHeight;
        fHcImages++;
        if (fHcLogs < 16 || newMax || (shrunk && fHcShrunkLogs++ < 16)) {
            fHcLogs++;
            FBLOG("hwcursor: image %llu: %ux%u hot %u,%u (mode %ux%u, scale %u/%u%s) -> %ux%u on the plane", fHcImages,
                  (unsigned)ci.cursorWidth, (unsigned)ci.cursorHeight, (unsigned)ci.cursorHotSpotX,
                  (unsigned)ci.cursorHotSpotY, mw, mh, en, ed, shrunk ? ", shrunk to fit" : "", sw, sh);
        }
        IOSimpleLockLock(fHcLock);
        memcpy(fHcPend, fHcTmp, kHcBytes);
        fHcDirty = true;
        fHcHave = true;
        fHcHotX = ci.cursorHotSpotX; fHcHotY = ci.cursorHotSpotY;
        fHcNum = num; fHcDen = den; fHcSW = sw; fHcSH = sh;          /* position: mode -> panel */
        fHcSHotX = (uint32_t)(((uint64_t)ci.cursorHotSpotX * en) / ed);   /* hotspot: in the (shrunk) image */
        fHcSHotY = (uint32_t)(((uint64_t)ci.cursorHotSpotY * en) / ed);
        IOSimpleLockUnlock(fHcLock);
        hcKick();
        if (shrunk || fHcImages <= 2) hcPublish();
        return kIOReturnSuccess;
    }



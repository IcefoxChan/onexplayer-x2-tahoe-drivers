
import sys,re
p=sys.argv[1]; s=open(p).read(); o=s
a='''    bool fRetina = false;
'''
b='''    bool fRetina = false;
    /* 1.0.21 (JOJ-38): Retina-only programmed modes. With fRetina, a scale-resolutions timing whose source size is under
       4/5 of the native raster (1280x800, 1440x900, 1680x1050, 1920x1200, 800x500 .. 1600x1000: plain 1x modes) is
       refused, so CoreDisplay no longer publishes a 1x mode with the same "looks like" size as a 2x HiDPI mode and
       files the HiDPI one under kCGDisplayShowDuplicateLowResolutionModes. Left: the native 2560x1600 and the 2x
       backings 2048x1280 .. 3840x2400, which CoreGraphics lists as 1024x640 .. 1920x1200 HiDPI. NVRAM meowxe3-hidpi-1x=1
       (or meowxe3-no-retina=1) restores every 1x programmed mode of 1.0.20. */
    bool fRetinaOnly = false;
'''
assert s.count(a)==1; s=s.replace(a,b)
a='''        fRetina = nmx_xnu_nvram_int("meowxe3-no-retina") != 1 && fImageMmW && fImageMmH;
'''
b='''        fRetina = nmx_xnu_nvram_int("meowxe3-no-retina") != 1 && fImageMmW && fImageMmH;
        fRetinaOnly = fRetina && nmx_xnu_nvram_int("meowxe3-hidpi-1x") != 1;
        FBLOG("HiDPI: %s", fRetinaOnly ? "Retina-only programmed modes (1x sizes under 4/5 native refused; NVRAM meowxe3-hidpi-1x=1 restores them)"
                                       : "1x programmed modes kept");
'''
assert s.count(a)==1; s=s.replace(a,b)
a='''        if ((uint64_t)sw * sh > kNmxScaleMaxPixels) return false;
'''
b='''        if ((uint64_t)sw * sh > kNmxScaleMaxPixels) return false;
        /* 1.0.21 (JOJ-38): no 1x duplicates of the HiDPI sizes (see fRetinaOnly) */
        if (fRetinaOnly && !((uint64_t)sw * 5 >= (uint64_t)fLogWidth * 4 && (uint64_t)sh * 5 >= (uint64_t)fLogHeight * 4))
            return false;
'''
assert s.count(a)==1; s=s.replace(a,b)
open(p,'w').write(s); print("patched", len(o), "->", len(s))

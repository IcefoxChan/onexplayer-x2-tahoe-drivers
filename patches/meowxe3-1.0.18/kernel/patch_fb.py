
import sys
p='/tmp/meow-build-scanout/kernel-work/build/gpu-src/xkpi/xnu/nmx_fb.cpp'
s=open(p).read()
def rep(old,new,cnt=1):
    global s
    n=s.count(old)
    if n!=cnt: sys.exit('anchor count %d != %d: %r'%(n,cnt,old[:90]))
    s=s.replace(old,new)
rep('extern "C++" void nmx_gpu_accel_armed(IOService *gpu);   /* xnu/nmx_kext.cpp: releases the display hold */\n',
    'extern "C++" void nmx_gpu_accel_armed(IOService *gpu);   /* xnu/nmx_kext.cpp: releases the display hold */\n'+open('/tmp/meow-build-scanout/fb_helper.cpp').read())
# head 0 (NMXIntelGPUFB, accelerator head): the request and going home
rep('''        if (fn->isEqualTo("nmxMirrorEnd")) {
            if (fDev) nmx_fb_mirror_end(fDev, (int)(uintptr_t)p2);
            return kIOReturnSuccess;
        }''','''        if (fn->isEqualTo("nmxMirrorEnd")) {
            if (fDev) nmx_fb_mirror_end(fDev, (int)(uintptr_t)p2);
            return kIOReturnSuccess;
        }
        /* MeowXE3 1.0.18: direct scan-out of a presented surface (NMXAccel), and back to the panel's own buffers */
        if (fn->isEqualTo("nmxScanoutSurface"))
            return fDev ? nmxDirectScanout(fDev, 0, (NMXScanoutSurface *)p1, fRotFlags) : kIOReturnNotReady;
        if (fn->isEqualTo("nmxScanoutHome"))
            return (fDev && nmx_fb_direct_home(fDev, 0) == 0) ? kIOReturnSuccess : kIOReturnError;''')
rep('''        if (fn->isEqualTo("nmxExtHeadEnd")) {
            if (fDev) nmx_fb_ext_head_end(fDev);
            return kIOReturnSuccess;
        }''','''        if (fn->isEqualTo("nmxExtHeadEnd")) {
            if (fDev) nmx_fb_ext_head_end(fDev);
            return kIOReturnSuccess;
        }
        /* MeowXE3 1.0.18: a head-1 frame scanned out of its own surface (upright, the monitor's size), or home again */
        if (fn->isEqualTo("nmxScanoutSurface"))
            return fDev ? nmxDirectScanout(fDev, 1, (NMXScanoutSurface *)p1, 0) : kIOReturnNotReady;
        if (fn->isEqualTo("nmxScanoutHome"))
            return (fDev && nmx_fb_direct_home(fDev, 1) == 0) ? kIOReturnSuccess : kIOReturnError;''')
rep('''        setProperty("NMXExtHead", kOSBooleanTrue);
''','''        setProperty("NMXExtHead", kOSBooleanTrue);
        if (nmxDirectEnabled()) setProperty("NMXDirectScanout", kOSBooleanTrue);     /* MeowXE3 1.0.18 */
''')
rep('''            setProperty("built-in", kOSBooleanTrue);
''','''            setProperty("built-in", kOSBooleanTrue);
            if (nmxDirectEnabled()) setProperty("NMXDirectScanout", kOSBooleanTrue);     /* MeowXE3 1.0.18 */
''')
open(p,'w').write(s)
print('nmx_fb.cpp patched')


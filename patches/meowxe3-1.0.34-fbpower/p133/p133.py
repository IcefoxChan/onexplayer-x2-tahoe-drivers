# p133.py: MeowXE3 1.0.33 = 1.0.32 (1.0.30 boot power hold + open diag) + external-head open fix
# IOFramebuffer::open returns the last err it saw; for an offline head (nothing connected) that is the
# getAttribute(kIOHardwareCursorAttribute) answer, and the external head answered kIOReturnUnsupported. So the boot
# WindowServer's open of NMXIntelExtGPUFB failed (0xe00002c7, opened=1), it never sent kIOFBWSStartAttribute for it, the
# shared IOFBController's fWsWait kept bit 1, and IOGraphics never sent WindowServer the display-sleep notification:
# the boot WS kept submitting to a powered-off pipe -> 'Invalid display' -> display not ready -> watchdog. A replacement
# WS got success (open of an already opened fb) and worked. Now the head answers 0 (no hardware cursor), and an open
# that IOFramebuffer completed (opened) is reported as success.
import os, shutil
G = '/private/tmp/meow-build-gpurot'
X = G + '/kw/build/gpu-src/xkpi'
B = G + '/bak133'
os.makedirs(B, exist_ok=True)
p = X + '/xnu/nmx_fb.cpp'; o = B + '/nmx_fb.cpp.1032'
if not os.path.exists(o): shutil.copy2(p, o)
s = open(o).read()
def rep(a, b):
    global s
    assert s.count(a) == 1, ('anchor', a[:60], s.count(a))
    s = s.replace(a, b)
rep('''        if (attribute == kIOWindowServerActiveAttribute) { if (value) *value = 1; return kIOReturnSuccess; }
        return IOFramebuffer::getAttribute(attribute, value);
    }''', '''        if (attribute == kIOWindowServerActiveAttribute) { if (value) *value = 1; return kIOReturnSuccess; }
        /* 1.0.33: no hardware cursor on this head - answered, not Unsupported: IOFramebuffer::open of an offline head
           returns this call's result, and an error there failed WindowServer's open (see open) */
        if (attribute == kIOHardwareCursorAttribute) { if (value) *value = 0; return kIOReturnSuccess; }
        return IOFramebuffer::getAttribute(attribute, value);
    }''')
rep('''    IOReturn open() override {
        IOReturn r = IOFramebuffer::open();
        { static volatile SInt32 n = 0; nmxOpenDiag(this, &n, r, opened); }   /* 1.0.32 diag */
        /* registered with the accelerator only once opened''', '''    IOReturn open() override {
        IOReturn r = IOFramebuffer::open();
        { static volatile SInt32 n = 0; nmxOpenDiag(this, &n, r, opened); }   /* 1.0.32 diag */
        /* 1.0.33: IOFramebuffer::open hands back a stray err from an optional query once it has opened an offline head;
           a later open of the same (opened) head returns success, so report this one the same way. A failed open
           left the boot WindowServer without kIOFBWSStartAttribute for this head, and the controller (shared with the
           panel head) then never told it of display sleep (fWsWait) - the first display sleep's watchdog kill. */
        if (r != kIOReturnSuccess && opened && !isInactive()) {
            FBLOG("external head: open returned 0x%x after opening: reported as success", r);
            r = kIOReturnSuccess;
        }
        /* registered with the accelerator only once opened''')
open(p, 'w').write(s); print('p133 applied')

# p132.py: MeowXE3 1.0.32-diag = 1.0.30 + open() diagnostics kept in ioreg (MeowXE3OpenDiag) on both heads
import os, shutil
G = '/private/tmp/meow-build-gpurot'
X = G + '/kw/build/gpu-src/xkpi'
p = X + '/xnu/nmx_fb.cpp'; o = G + '/bak131/nmx_fb.cpp.1030'
s = open(o).read()
def rep(a, b):
    global s
    assert s.count(a) == 1, ('anchor', a[:60], s.count(a))
    s = s.replace(a, b)
helper = '''
/* 1.0.32 diag: the first 8 open() calls of a head, kept in its ioreg property MeowXE3OpenDiag */
static void nmxOpenDiag(IOService *fb, volatile SInt32 *n, IOReturn r, bool opened)
{
    SInt32 k = OSIncrementAtomic(n);
    if (k >= 8) return;
    char line[96];
    uint64_t ms = 0; absolutetime_to_nanoseconds(mach_absolute_time(), &ms); ms /= 1000000ull;
    snprintf(line, sizeof(line), "#%d t=%llums r=0x%x opened=%d pid=%d", (int)k, (unsigned long long)ms, r, (int)opened,
             proc_selfpid());
    OSArray *a = OSDynamicCast(OSArray, fb->getProperty("MeowXE3OpenDiag"));
    OSArray *na = a ? OSArray::withArray(a) : OSArray::withCapacity(8);
    OSString *str = OSString::withCString(line);
    if (na && str) { na->setObject(str); fb->setProperty("MeowXE3OpenDiag", na); }
    OSSafeReleaseNULL(str); OSSafeReleaseNULL(na);
    FBLOG("open diag %s", line);
}
'''
rep('static IOPMPowerState kFbPowerStates[2] = {', helper + '\nstatic IOPMPowerState kFbPowerStates[2] = {')
rep('''        nmx_trace("publish: cb open", 0);
        IOReturn r = IOFramebuffer::open();
        nmx_trace("publish: cb open done (ret)", (long)r);
''', '''        nmx_trace("publish: cb open", 0);
        IOReturn r = IOFramebuffer::open();
        nmx_trace("publish: cb open done (ret)", (long)r);
        { static volatile SInt32 n = 0; nmxOpenDiag(this, &n, r, opened); }   /* 1.0.32 diag */
''')
rep('''    IOReturn open() override {
        IOReturn r = IOFramebuffer::open();
        /* registered with the accelerator only once opened''', '''    IOReturn open() override {
        IOReturn r = IOFramebuffer::open();
        { static volatile SInt32 n = 0; nmxOpenDiag(this, &n, r, opened); }   /* 1.0.32 diag */
        /* registered with the accelerator only once opened''')
open(p, 'w').write(s); print('p132 applied')

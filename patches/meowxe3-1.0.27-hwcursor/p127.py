
import os, shutil, sys
G = '/private/tmp/meow-build-gpurot'
F = G + '/kw/build/gpu-src/xkpi/xnu/nmx_fb.cpp'
B = G + '/bak127'
os.makedirs(B, exist_ok=True)
orig = B + '/nmx_fb.cpp.1026'
if not os.path.exists(orig):
    shutil.copy2(F, orig)
s = open(orig).read()
def once(a, b):
    global s
    n = s.count(a)
    if n != 1: sys.exit('anchor x%d: %r' % (n, a[:70]))
    s = s.replace(a, b, 1)
i = s.find('    IOReturn setCursorImage(void *cursorImage) override {')
j = s.find('    IOReturn setCursorState(SInt32 x, SInt32 y, bool visible) override {')
assert 0 < i < j
s = s[:i] + open(G + '/p127/setcursorimage.cpp').read() + s[j:]
once('    static constexpr uint32_t kHcConvMax = 512;', '    static constexpr uint32_t kHcConvMax = 1024;   /* 1.0.27: the descriptor advertised for every mode */\n    enum { kHcWhyConvert = 1, kHcWhySize = 2, kHcWhyStage = 3 };\n    uint64_t fHcDiscovery = 0, fHcFallbacks = 0, fHcConvFails = 0, fHcShrunk = 0;\n    uint32_t fHcFailWhy = 0, fHcFailW = 0, fHcFailH = 0;\n    unsigned fHcShrunkLogs = 0;')
once('            {"plane-hides", b[4]}, {"plane-fails", b[5]}, {"plane-last-err", b[6]}, {"plane-skipped", b[7]},',
     '            {"plane-hides", b[4]}, {"plane-fails", b[5]}, {"plane-last-err", b[6]}, {"plane-skipped", b[7]},\n            {"discovery", fHcDiscovery}, {"fallbacks", fHcFallbacks}, {"convert-fails", fHcConvFails},\n            {"shrunk", fHcShrunk}, {"fallback-why", fHcFailWhy}, {"fallback-w", fHcFailW}, {"fallback-h", fHcFailH},\n            {"descriptor", kHcConvMax}, {"version", 1027},')
once('OSDictionary *d = OSDictionary::withCapacity(20);', 'OSDictionary *d = OSDictionary::withCapacity(32);')
once('cursor plane %ux%u ARGB, rot %u deg", kHcDim, kHcDim, fRotateDeg);', 'cursor plane %ux%u ARGB, rot %u deg, descriptor %ux%u (1.0.27)", kHcDim, kHcDim, fRotateDeg, kHcConvMax, kHcConvMax);')
open(F, 'w').write(s)
print('p127 applied')


once('{"declined", fHcDeclined}', '{"declined", fHcFallbacks}')
once('            hcHide();\n            hcPublish();\n            return kIOReturnUnsupported;', '            hcHide();\n            fHcPubWant = true;          /* published by the worker: setProperty allocates, not in this context */\n            hcKick();\n            return kIOReturnUnsupported;')
once('        if (shrunk || fHcImages <= 2) hcPublish();\n', '')
once('        if (img || fHcRuns <= 4 || (fHcRuns & 511) == 0) hcPublish();', '        if (img || fHcPubWant || fHcRuns <= 4 || (fHcRuns & 511) == 0) { fHcPubWant = false; hcPublish(); }')
once('    unsigned fHcShrunkLogs = 0;', '    unsigned fHcShrunkLogs = 0;\n    volatile bool fHcPubWant = false;')
open(F, 'w').write(s)
print('p127 applied (2)')


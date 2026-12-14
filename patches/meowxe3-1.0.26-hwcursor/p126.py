
import os, shutil, sys
G = '/private/tmp/meow-build-gpurot'
S = G + '/kw/build/gpu-src'
P = G + '/p126'
files = {
 'fb': S + '/xkpi/xnu/nmx_fb.cpp',
 'br': S + '/xkpi/override/src/nmx_fb_bridge.c',
 'h1': S + '/xkpi/bsdcompat/include/nmx_port.h',
 'h2': S + '/xkpi/bsdcompat/include/nmxxnu/nmx_port.h',
 'cm': S + '/kpi/drm-kmod/drivers/gpu/drm/drm_client_modeset.c',
}
B = G + '/bak126'
os.makedirs(B, exist_ok=True)
for k, f in files.items():
    dst = B + '/' + k + '-' + os.path.basename(f)
    if not os.path.exists(dst):
        shutil.copy2(f, dst)
    shutil.copy2(dst, f)          # always patch from the 1.0.25 original
src = {k: open(f).read() for k, f in files.items()}
def once(k, a, b, first=False):
    n = src[k].count(a)
    if n != 1 and not (first and n >= 1):
        sys.exit('anchor %s x%d: %r' % (k, n, a[:80]))
    src[k] = src[k].replace(a, b, 1)
rd = lambda n: open(P + '/' + n).read()
# --- nmx_fb.cpp
once('fb', '    volatile bool fStopping = false;\n    int fFlags = 0;\n', '    volatile bool fStopping = false;\n    int fFlags = 0;\n' + rd('fb_members.cpp'))
once('fb', '        fCurMode = 1;\n        fScaledCount = 0;\n        bzero(&fCur, sizeof(fCur));\n',
     '        hcInit();                       /* MeowXE3 1.0.26 */\n        fCurMode = 1;\n        fScaledCount = 0;\n        bzero(&fCur, sizeof(fCur));\n')
once('fb', '        fStopping = true;\n        if (fBacklight) { fBacklight->detach(this);',
     '        fStopping = true;\n        hcFini();                       /* MeowXE3 1.0.26 */\n        if (fBacklight) { fBacklight->detach(this);')
ga = '        if (attribute == kIOWindowServerActiveAttribute) { if (value) *value = 1; return kIOReturnSuccess; }\n        return IOFramebuffer::getAttribute(attribute, value);'
i = src['fb'].find(ga); j = src['fb'].find('class NMXIntelExtGPUFB')
assert 0 < i < j, (i, j)
src['fb'] = src['fb'][:i] + ga.replace('        return IOFramebuffer', '        if (attribute == kIOHardwareCursorAttribute) {   /* MeowXE3 1.0.26 */\n            if (value) *value = fHwCursor ? 1 : 0;\n            return kIOReturnSuccess;\n        }\n        return IOFramebuffer') + src['fb'][i + len(ga):]
pw = '            if (on) pipePowerEvent(true);\n'
i = src['fb'].find(pw); assert 0 < i < j and src['fb'].count(pw) == 1
src['fb'] = src['fb'].replace(pw, pw + '            if (on && fHwCursor) hcKick();   /* MeowXE3 1.0.26: the plane again after the outputs are lit */\n', 1)
# --- bridge
once('br', 'static void bridge_free(struct nmx_fb *fb)\n{\n', 'static void cur_free(struct nmx_fb *fb);    /* MeowXE3 1.0.26 */\nstatic void bridge_free(struct nmx_fb *fb)\n{\n    cur_free(fb);\n')
src['br'] = src['br'].rstrip('\n') + '\n' + rd('bridge_add.c')
# --- headers
hd = '\n/* MeowXE3 1.0.26: the panel pipe\'s hardware cursor plane (256x256 premultiplied ARGB in panel orientation; x,y its\n * top-left in panel pixels; img NULL keeps the image; returns 0 or an errno, EAGAIN while the outputs are dark) */\nint nmx_fb_cursor_update(void *dev, const uint32_t *img, int x, int y, int visible);\nvoid nmx_fb_cursor_stats(void *dev, uint64_t *out);   /* 8 counters */\n'
for k in ('h1', 'h2'):
    once(k, 'int nmx_fb_flip(void *dev);\n', 'int nmx_fb_flip(void *dev);' + hd)
# --- drm_client_modeset.c
once('cm', 'static int drm_client_modeset_commit_atomic(', '/* MeowXE3 1.0.26: set by the bridge once it drives the cursor plane (nmx_fb_cursor_update): the client\'s commits\n * (every flip, dpms) then leave cursor planes as they are instead of disabling them */\nint nmx_fb_hwcursor_keep;\n\nstatic int drm_client_modeset_commit_atomic(')
once('cm', '\tdrm_for_each_plane(plane, dev) {\n\t\tstruct drm_plane_state *plane_state;\n\n\t\tplane_state = drm_atomic_get_plane_state(state, plane);',
     '\tdrm_for_each_plane(plane, dev) {\n\t\tstruct drm_plane_state *plane_state;\n\n\t\tif (plane->type == DRM_PLANE_TYPE_CURSOR && nmx_fb_hwcursor_keep)\n\t\t\tcontinue;\t/* MeowXE3 1.0.26 */\n\n\t\tplane_state = drm_atomic_get_plane_state(state, plane);')
for k, f in files.items():
    open(f, 'w').write(src[k])
print('p126 applied')


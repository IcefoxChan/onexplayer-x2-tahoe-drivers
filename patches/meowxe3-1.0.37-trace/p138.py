# p138.py: MeowXE3 1.0.38 = 1.0.37 + the panel's VBL (WindowServer's vsync) locked to the hardware vblank.
# Before: IOFramebuffer's VBL interrupt was a free-running thread_call timer at the mode's refresh, never aligned with the
# panel's real vblank, so WindowServer composited at a random phase and frames slipped a vblank (24/30 fps video judder).
# NVRAM meowxe3-vbl-lock=2: off (free timer as before), meowxe3-vbl-phase-us=N: tick N us after the hardware vblank.
import os, shutil
G = '/private/tmp/meow-build-gpurot'
K = G + '/kw/build/gpu-src'
X = K + '/xkpi'
D = K + '/kpi/drm-kmod/drivers'
B = G + '/bak138'
os.makedirs(B, exist_ok=True)
def load(p):
    o = B + '/' + os.path.basename(p) + '.1037'
    if not os.path.exists(o): shutil.copy2(p, o)
    return open(o).read()
def rep(s, a, b):
    assert s.count(a) == 1, ('anchor', a[:80], s.count(a))
    return s.replace(a, b)

p = X + '/xnu/nmx_kext.cpp'; s = load(p)
s = rep(s, 'extern "C" void nmx_tr_flip(unsigned int pipe)   /* drm_vblank.c send_vblank_event, under dev->event_lock */\n',
'''/* 1.0.38: the panel's (pipe 0) last hardware vblank, for the VBL timer's phase (nmx_fb.cpp vblFire) */
extern "C" { volatile uint64_t nmx_hw_vbl_t = 0, nmx_hw_vbl_n = 0; }
extern "C" void nmx_tr_vbl(unsigned int pipe)   /* drm_vblank.c drm_handle_vblank */
{
    if (pipe == 0) { nmx_hw_vbl_t = mach_absolute_time(); nmx_hw_vbl_n++; }
    nmx_tr(5, 0, pipe);
}
extern "C" void nmx_tr_flip(unsigned int pipe)   /* drm_vblank.c send_vblank_event, under dev->event_lock */
''')
open(p, 'w').write(s)

p = D + '/gpu/drm/drm_vblank.c'; s = load(p)
s = rep(s, 'extern void nmx_tr_flip(unsigned int);\n', 'extern void nmx_tr_flip(unsigned int);\nextern void nmx_tr_vbl(unsigned int);\n')
s = rep(s, '\tnmx_tr(5, 0, pipe);\n\twake_up(&vblank->queue);\n', '\tnmx_tr_vbl(pipe);\n\twake_up(&vblank->queue);\n')
open(p, 'w').write(s)

p = X + '/xnu/nmx_fb.cpp'; s = load(p)
s = rep(s, 'extern "C" { extern volatile uint32_t nmx_tr_mhz;', 'extern "C" { extern volatile uint64_t nmx_hw_vbl_t; int nmx_xnu_nvram_int(const char *key); }   /* 1.0.38 */\nextern "C" { extern volatile uint32_t nmx_tr_mhz;')
s = rep(s, '''    static void vblFire(thread_call_param_t p0, thread_call_param_t) {
        NMXGPUFB *me = (NMXGPUFB *)p0;
        if (me->fStopping) return;
        if (me->fVbl.proc) me->fVbl.proc(me->fVbl.target, me->fVbl.ref);
        uint64_t period;
        nanoseconds_to_absolutetime(me->fFrameNs, &period);
        uint64_t now = mach_absolute_time();
        me->fVblNext = (me->fVblNext && me->fVblNext + period > now) ? me->fVblNext + period : now + period;
        thread_call_enter_delayed(me->fVblTimer, me->fVblNext);
    }
''', '''    /*
     * 1.0.38 vbl-lock: on the panel (the accelerator's head) each tick is put on the grid of the hardware vblank
     * (drm_handle_vblank, pipe 0: nmx_hw_vbl_t) plus meowxe3-vbl-phase-us, instead of free-running from boot. The
     * free timer's phase against the real vblank was arbitrary and drifted, so WindowServer composited at a random point
     * of the scan-out and a frame that would have made the next vblank waited one more (24/30 fps video: 33/42/50 ms
     * instead of an even cadence). The hardware vblank interrupt is on while frames flip; when it is off (idle) the
     * last one keeps the grid. Off: NVRAM meowxe3-vbl-lock=2 (re-read about once a second). Trace type 13 per tick.
     */
    static void vblFire(thread_call_param_t p0, thread_call_param_t) {
        NMXGPUFB *me = (NMXGPUFB *)p0;
        if (me->fStopping) return;
        const bool panel = (me->fFlags & kFbAccelHead) != 0;
        if (panel) nmx_tr(13, nmx_hw_vbl_t, 0);
        if (me->fVbl.proc) me->fVbl.proc(me->fVbl.target, me->fVbl.ref);
        uint64_t period;
        nanoseconds_to_absolutetime(me->fFrameNs, &period);
        uint64_t now = mach_absolute_time();
        uint64_t next = (me->fVblNext && me->fVblNext + period > now) ? me->fVblNext + period : now + period;
        if (panel) {
            static uint64_t cfgAt; static int lockOn = 1; static uint64_t phase = 0;
            if (now - cfgAt > 1000000000ull) {
                cfgAt = now;
                lockOn = nmx_xnu_nvram_int("meowxe3-vbl-lock") != 2;
                const int ph = nmx_xnu_nvram_int("meowxe3-vbl-phase-us");
                phase = ph > 0 && ph < 100000 ? (uint64_t)ph * 1000ull : 0;
            }
            const uint64_t hw = nmx_hw_vbl_t;
            if (lockOn && hw && period && now > hw && now - hw < 2000000000ull) {
                const uint64_t ph = phase % period;
                uint64_t k = (next - hw + period / 2) / period;
                uint64_t g = hw + k * period + ph;
                while (g <= now + period / 4) g += period;
                next = g;
            }
        }
        me->fVblNext = next;
        thread_call_enter_delayed(me->fVblTimer, next);
    }
''')
open(p, 'w').write(s)
print('p138 applied')

# p134.py: MeowXE3 1.0.34 = 1.0.33 + display-sleep ordering: power-down delayed 750 ms after PM's will-change
# IOFBController's systemWork runs checkPowerWork (setAttribute(kIOPowerAttribute,0): pipe WillPowerOff, DPMS off) before
# it sends WindowServer the sleep notification in the same pass. A frame WindowServer submitted in between hit the
# disabled pipe ('Fallback GPU Display Pipe transaction submission failed' before displayWillSleep): the display stayed
# unready and the watchdog killed WindowServer 10 s later (seen on a 3rd sleep after the 1.0.33 fix, also on replacement
# WindowServers before). Now a power-down of the on panel head reaches IOFramebuffer::setPowerState 750 ms later, from a
# thread call: powerStateWillChangeTo has already cleared isUsable, so WindowServer is told first and stops drawing.
# NVRAM meowxe3-fbpwr-delay=2 turns the delay off.
import os, shutil
G = '/private/tmp/meow-build-gpurot'
X = G + '/kw/build/gpu-src/xkpi'
B = G + '/bak134'
os.makedirs(B, exist_ok=True)
p = X + '/xnu/nmx_fb.cpp'; o = B + '/nmx_fb.cpp.1033'
if not os.path.exists(o): shutil.copy2(p, o)
s = open(o).read()
def rep(a, b):
    global s
    assert s.count(a) == 1, ('anchor', a[:60], s.count(a))
    s = s.replace(a, b)
rep('''    volatile int fPmHold = 0;
''', '''    volatile int fPmHold = 0;
    /* 1.0.34: delayed power-down (pwrDelayFire) */
    thread_call_t fPwrDelay = nullptr;
    unsigned long fPwrDelayOrd = 0;
    IOService *fPwrDelayDev = nullptr;
    volatile SInt32 fPwrDelays = 0;
''')
rep('''        nmx_trace("publish: cb setPowerState", (long)ordinal);
        if (fFlags & kFbIOGraphicsPower)
            return IOFramebuffer::setPowerState(ordinal, whatDevice);
''', '''        nmx_trace("publish: cb setPowerState", (long)ordinal);
        if (fFlags & kFbIOGraphicsPower) {
            /* 1.0.34: leaving the on state: let IOGraphics tell WindowServer first (pwrDelayFire) */
            if (ordinal < 2 && getPowerState() >= 2 && fPwrDelay != nullptr && !fStopping) {
                fPwrDelayOrd = ordinal;
                fPwrDelayDev = whatDevice;
                OSIncrementAtomic(&fPwrDelays);
                uint64_t d;
                clock_interval_to_deadline(750, kMillisecondScale, &d);
                thread_call_enter_delayed(fPwrDelay, d);
                return 45 * 1000 * 1000;    /* acknowledged by IOFramebuffer's checkPowerWork (or pwrDelayFire) */
            }
            return IOFramebuffer::setPowerState(ordinal, whatDevice);
        }
''')
rep('''    void pmHoldRelease(int why) {''', '''    static void pwrDelayFire(thread_call_param_t p0, thread_call_param_t) {
        NMXGPUFB *me = (NMXGPUFB *)p0;
        IOReturn r = me->IOFramebuffer::setPowerState(me->fPwrDelayOrd, me->fPwrDelayDev ? me->fPwrDelayDev : me);
        if (r == kIOPMAckImplied) me->acknowledgeSetPowerState();
        me->setProperty("MeowXE3PwrDelays", (unsigned long long)me->fPwrDelays, 32);
    }
    void pmHoldRelease(int why) {''')
rep('''            (fPmHoldCall = thread_call_allocate(pmHoldFire, this)) != nullptr) {''', '''            (fPmHoldCall = thread_call_allocate(pmHoldFire, this)) != nullptr) {
            if (nmx_xnu_nvram_int("meowxe3-fbpwr-delay") != 2) fPwrDelay = thread_call_allocate(pwrDelayFire, this);   /* 1.0.34 */''')
rep('''        if (fPmHoldCall) {               /* 1.0.30 */''', '''        if (fPwrDelay) {                 /* 1.0.34: a pending power-down still runs (PM waits for its ack) */
            while (!thread_call_free(fPwrDelay)) IOSleep(5);
            fPwrDelay = nullptr;
        }
        if (fPmHoldCall) {               /* 1.0.30 */''')
open(p, 'w').write(s); print('p134 applied')

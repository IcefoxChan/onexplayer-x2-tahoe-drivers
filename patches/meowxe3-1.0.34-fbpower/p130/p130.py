# p130.py: MeowXE3 1.0.30 = 1.0.29 + boot power hold for the panel framebuffer
# At boot NMXIntelGPUFB registered its power driver while its parent (NMXGPU) was still coming up, so it started at
# state 0; once AppleBacklightDisplay joined as its power child, IOFramebuffer's temporary clamp (ChildProxy) stopped
# counting and the display's own desire (state 1, no input power) kept the fb at 0 - and the display was then capped at 0
# too (IODisplay::maxCapabilityForDomainState: no kIOPMPowerOn from the fb). The panel was lit, but PM said off. The
# first display sleep then had nothing to power down, and the first wake ran IOFramebuffer's 0->2 power-on under a
# WindowServer that had never seen a sleep: no IOFBSetDisplayModeAndDepth, 'Display not ready', watchdog kill.
# Now: changePowerStateTo(2) right after registerPowerDriver (as IONDRVFramebuffer's initForPM holds doze), released
# (changePowerStateTo(0)) once the fb is at 2 and its IODisplay child is at a state that needs power (>= 2), so display
# sleep still follows the display, or after 60 s. NVRAM meowxe3-fbpm-hold=2 turns the hold off.
import os, shutil
G = '/private/tmp/meow-build-gpurot'
X = G + '/kw/build/gpu-src/xkpi'
B = G + '/bak130'
os.makedirs(B, exist_ok=True)
p = X + '/xnu/nmx_fb.cpp'; o = B + '/nmx_fb.cpp.1029'
if not os.path.exists(o): shutil.copy2(p, o)
s = open(o).read()
def rep(a, b):
    global s
    assert s.count(a) == 1, ('anchor', a[:60], s.count(a))
    s = s.replace(a, b)
rep('#include <IOKit/graphics/IODisplay.h>\n', '#include <IOKit/graphics/IODisplay.h>\n#include <IOKit/IOService.h>\n')
rep('''    thread_call_t fMemTimer = nullptr;      /* MeowXE3: per-app GPU memory report, every 5 s (memFire) */
''', '''    thread_call_t fMemTimer = nullptr;      /* MeowXE3: per-app GPU memory report, every 5 s (memFire) */
    /* MeowXE3 1.0.30: boot power hold (pmHoldFire). 0 off, 1 holding, 2 released (display child powered), 3 timeout */
    thread_call_t fPmHoldCall = nullptr;
    volatile int fPmHold = 0;
    int fPmHoldTicks = 0;
''')
rep('''        clock_interval_to_deadline(5, kSecondScale, &d);
        thread_call_enter_delayed(me->fMemTimer, d);
    }
''', '''        clock_interval_to_deadline(5, kSecondScale, &d);
        thread_call_enter_delayed(me->fMemTimer, d);
    }

    /*
     * MeowXE3 1.0.30: the highest power state of this framebuffer's IODisplay power children (0 with none). IODisplay's
     * states 2 and 3 need kIOPMPowerOn from the framebuffer, so with one there the children keep the fb at 2 by themselves.
     */
    unsigned long pmDisplayState() {
        unsigned long best = 0;
        OSIterator *it = getChildIterator(gIOPowerPlane);
        if (it == nullptr) return 0;
        while (OSObject *o = it->getNextObject()) {
            IORegistryEntry *conn = OSDynamicCast(IORegistryEntry, o);
            IODisplay *d = conn ? OSDynamicCast(IODisplay, conn->getChildEntry(gIOPowerPlane)) : nullptr;
            if (d != nullptr) { unsigned long st = d->getPowerState(); if (st > best) best = st; }
        }
        it->release();
        return best;
    }
    void pmHoldRelease(int why) {
        fPmHold = why;
        setProperty("MeowXE3PMHold", (unsigned long long)why, 32);
        changePowerStateTo(0);          /* the device desire goes; the IODisplay child's desire decides from now on */
        FBLOG("boot power hold released (%s): fb state %lu, display state %lu", why == 2 ? "display powered" : "timeout",
              (unsigned long)getPowerState(), pmDisplayState());
    }
    static void pmHoldFire(thread_call_param_t p0, thread_call_param_t) {
        NMXGPUFB *me = (NMXGPUFB *)p0;
        if (me->fStopping || me->fPmHold != 1) return;
        if (me->getPowerState() >= 2 && me->pmDisplayState() >= 2) { me->pmHoldRelease(2); return; }
        if (++me->fPmHoldTicks >= 120) { me->pmHoldRelease(3); return; }
        uint64_t d;
        clock_interval_to_deadline(500, kMillisecondScale, &d);
        thread_call_enter_delayed(me->fPmHoldCall, d);
    }
''')
rep('''        if (!(fFlags & kFbNoPower))
            registerPowerDriver(this, (fFlags & kFbIOGraphicsPower) ? kFbPowerStates3 : kFbPowerStates,
                                (fFlags & kFbIOGraphicsPower) ? 3 : 2);
        nmx_trace("publish: start: done", 0);
''', '''        if (!(fFlags & kFbNoPower))
            registerPowerDriver(this, (fFlags & kFbIOGraphicsPower) ? kFbPowerStates3 : kFbPowerStates,
                                (fFlags & kFbIOGraphicsPower) ? 3 : 2);
        /* MeowXE3 1.0.30: on at boot, as the panel is (see pmHoldFire); NVRAM meowxe3-fbpm-hold=2 skips it */
        if (!(fFlags & kFbNoPower) && (fFlags & kFbIOGraphicsPower) && nmx_xnu_nvram_int("meowxe3-fbpm-hold") != 2 &&
            (fPmHoldCall = thread_call_allocate(pmHoldFire, this)) != nullptr) {
            fPmHold = 1;
            setProperty("MeowXE3PMHold", 1ULL, 32);
            changePowerStateTo(2);
            uint64_t d;
            clock_interval_to_deadline(500, kMillisecondScale, &d);
            thread_call_enter_delayed(fPmHoldCall, d);
            FBLOG("boot power hold: fb state %lu, desire 2 until the display child is powered", (unsigned long)getPowerState());
        }
        nmx_trace("publish: start: done", 0);
''')
rep('''            fMemTimer = nullptr;
        }
        nmxGsStop(fDev);''', '''            fMemTimer = nullptr;
        }
        if (fPmHoldCall) {               /* 1.0.30 */
            thread_call_cancel(fPmHoldCall);
            while (!thread_call_free(fPmHoldCall)) { thread_call_cancel(fPmHoldCall); IOSleep(5); }
            fPmHoldCall = nullptr;
        }
        nmxGsStop(fDev);''')
open(p, 'w').write(s); print('p130 applied')
